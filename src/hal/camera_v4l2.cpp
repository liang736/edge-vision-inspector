#include "hal/camera_v4l2.h"

#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "common/logger.h"

namespace evi {
namespace {

int xioctl(int fd, unsigned long req, void* arg) {
  int r = 0;
  do {
    r = ::ioctl(fd, req, arg);
  } while (r == -1 && errno == EINTR);
  return r;
}

bool probe_video_capture(const std::string& dev) {
  const int fd = ::open(dev.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return false;
  struct v4l2_capability cap {};
  bool ok = false;
  if (xioctl(fd, VIDIOC_QUERYCAP, &cap) == 0) {
    const uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS)
                              ? cap.device_caps
                              : cap.capabilities;
    if ((caps & V4L2_CAP_VIDEO_CAPTURE) && (caps & V4L2_CAP_STREAMING)) {
      // 跳过 mxc_vout/pxp 等非 UVC 设备，优先确认可枚举格式
      struct v4l2_fmtdesc fmt {};
      fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
      if (xioctl(fd, VIDIOC_ENUM_FMT, &fmt) == 0) ok = true;
    }
  }
  ::close(fd);
  return ok;
}

}  // namespace

V4l2CameraSource::V4l2CameraSource(std::string device_path, int width,
                                   int height, int fps)
    : requested_path_(std::move(device_path)),
      width_(width),
      height_(height),
      fps_(fps) {}

V4l2CameraSource::~V4l2CameraSource() { close(); }

bool V4l2CameraSource::has_valid_jpeg_markers(const uint8_t* data, size_t len) {
  if (data == nullptr || len < 4) return false;
  if (data[0] != 0xFF || data[1] != 0xD8) return false;
  // 允许尾部极少数填充 0x00 字节，向前回溯查找 EOI 0xFF 0xD9
  size_t end = len;
  while (end >= 2 && data[end - 1] == 0x00) --end;
  return end >= 2 && data[end - 2] == 0xFF && data[end - 1] == 0xD9;
}

std::string V4l2CameraSource::discover_capture_device() {
  // 正点原子 i.MX6ULL USB UVC 摄像头通常在 /dev/video2 或 /dev/video1，也兼容 /dev/video0
  const int candidates[] = {2, 1, 0, 3, 4};
  for (int idx : candidates) {
    const std::string dev = "/dev/video" + std::to_string(idx);
    if (probe_video_capture(dev)) return dev;
  }
  return "";
}

bool V4l2CameraSource::configure_format() {
  // 640x480 及以下优先 YUYV（NEON 色彩转换 ~4ms，避免单核 ARM 软解 MJPEG 卡顿与日志刷屏）
  const uint32_t prefs_small[] = {V4L2_PIX_FMT_YUYV, V4L2_PIX_FMT_MJPEG};
  const uint32_t prefs_large[] = {V4L2_PIX_FMT_MJPEG, V4L2_PIX_FMT_YUYV};
  const uint32_t* prefs = (width_ <= 640 && height_ <= 480) ? prefs_small : prefs_large;
  for (int i = 0; i < 2; ++i) {
    const uint32_t pf = prefs[i];
    struct v4l2_format fmt {};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.width = static_cast<uint32_t>(width_);
    fmt.fmt.pix.height = static_cast<uint32_t>(height_);
    fmt.fmt.pix.pixelformat = pf;
    fmt.fmt.pix.field = V4L2_FIELD_NONE;
    if (xioctl(fd_, VIDIOC_S_FMT, &fmt) == 0 &&
        (fmt.fmt.pix.pixelformat == V4L2_PIX_FMT_MJPEG ||
         fmt.fmt.pix.pixelformat == V4L2_PIX_FMT_YUYV)) {
      width_ = static_cast<int>(fmt.fmt.pix.width);
      height_ = static_cast<int>(fmt.fmt.pix.height);
      pixfmt_ = fmt.fmt.pix.pixelformat;

      struct v4l2_streamparm sp {};
      sp.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
      sp.parm.capture.timeperframe.numerator = 1;
      sp.parm.capture.timeperframe.denominator = static_cast<uint32_t>(fps_);
      xioctl(fd_, VIDIOC_S_PARM, &sp);
      return true;
    }
  }
  return false;
}

bool V4l2CameraSource::init_mmap_buffers() {
  struct v4l2_requestbuffers req {};
  req.count = 4;
  req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  req.memory = V4L2_MEMORY_MMAP;
  if (xioctl(fd_, VIDIOC_REQBUFS, &req) != 0 || req.count < 2) return false;

  buffers_.resize(req.count);
  for (uint32_t i = 0; i < req.count; ++i) {
    struct v4l2_buffer buf {};
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index = i;
    if (xioctl(fd_, VIDIOC_QUERYBUF, &buf) != 0) return false;
    void* ptr = ::mmap(nullptr, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED,
                       fd_, static_cast<off_t>(buf.m.offset));
    if (ptr == MAP_FAILED) return false;
    buffers_[i].start = ptr;
    buffers_[i].length = buf.length;
    if (xioctl(fd_, VIDIOC_QBUF, &buf) != 0) return false;
  }
  enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  if (xioctl(fd_, VIDIOC_STREAMON, &type) != 0) return false;
  streaming_ = true;
  return true;
}

bool V4l2CameraSource::open() {
  close();
  active_path_ = (requested_path_.empty() || requested_path_ == "auto")
                     ? discover_capture_device()
                     : requested_path_;
  if (active_path_.empty()) return false;

  fd_ = ::open(active_path_.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd_ < 0) return false;

  if (!configure_format() || !init_mmap_buffers()) {
    close();
    return false;
  }
  EVI_LOG_INFO("v4l2", "已打开 %s (%dx%d fmt=%s)", active_path_.c_str(), width_,
               height_, pixfmt_ == V4L2_PIX_FMT_MJPEG ? "MJPG" : "YUYV");
  return true;
}

bool V4l2CameraSource::grab(cv::Mat& out_bgr) {
  if (!is_open()) return false;
  struct pollfd pfd {};
  pfd.fd = fd_;
  pfd.events = POLLIN;
  const int prc = ::poll(&pfd, 1, 1500);
  if (prc <= 0) return false;

  struct v4l2_buffer buf {};
  buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  buf.memory = V4L2_MEMORY_MMAP;
  if (xioctl(fd_, VIDIOC_DQBUF, &buf) != 0) return false;

  // 若内核队列中积压了多帧，排空旧帧仅保留最新帧，消除实时画面延迟堆积
  while (true) {
    struct v4l2_buffer next {};
    next.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    next.memory = V4L2_MEMORY_MMAP;
    if (xioctl(fd_, VIDIOC_DQBUF, &next) != 0) break;
    xioctl(fd_, VIDIOC_QBUF, &buf);
    buf = next;
  }

  bool decoded = false;
  if (buf.index < buffers_.size() && buf.bytesused > 0) {
    const auto* raw = static_cast<const uint8_t*>(buffers_[buf.index].start);
    if (pixfmt_ == V4L2_PIX_FMT_MJPEG) {
      if (has_valid_jpeg_markers(raw, buf.bytesused)) {
        cv::Mat enc(1, static_cast<int>(buf.bytesused), CV_8UC1,
                    const_cast<uint8_t*>(raw));
        out_bgr = cv::imdecode(enc, cv::IMREAD_COLOR);
        decoded = !out_bgr.empty();
      }
    } else if (pixfmt_ == V4L2_PIX_FMT_YUYV) {
      const size_t expected = static_cast<size_t>(width_ * height_ * 2);
      if (buf.bytesused >= expected) {
        cv::Mat yuyv(height_, width_, CV_8UC2, const_cast<uint8_t*>(raw));
        cv::cvtColor(yuyv, out_bgr, cv::COLOR_YUV2BGR_YUYV);
        decoded = !out_bgr.empty();
      }
    }
  }
  xioctl(fd_, VIDIOC_QBUF, &buf);
  return decoded;
}

void V4l2CameraSource::close() {
  if (fd_ >= 0 && streaming_) {
    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    xioctl(fd_, VIDIOC_STREAMOFF, &type);
    streaming_ = false;
  }
  for (auto& b : buffers_) {
    if (b.start != nullptr && b.start != MAP_FAILED) {
      ::munmap(b.start, b.length);
    }
  }
  buffers_.clear();
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

}  // namespace evi
