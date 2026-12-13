#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "hal/camera_source.h"

namespace evi {

// 原生 Linux V4L2 mmap 环形缓冲采集源：
// - 支持自动扫描 /dev/video* 寻找具备 V4L2_CAP_VIDEO_CAPTURE 的 UVC 设备
// - 优先协商 MJPG（含 SOI 0xFFD8 / EOI 0xFFD9 完整性校验），次选 YUYV
class V4l2CameraSource : public ICameraSource {
 public:
  V4l2CameraSource(std::string device_path = "auto", int width = 640,
                   int height = 480, int fps = 30);
  ~V4l2CameraSource() override;

  bool open() override;
  bool grab(cv::Mat& out_bgr) override;
  void close() override;
  bool is_open() const override { return fd_ >= 0 && streaming_; }
  std::string name() const override { return "v4l2:" + active_path_; }

  static bool has_valid_jpeg_markers(const uint8_t* data, size_t len);
  static std::string discover_capture_device();

 private:
  struct MmapBuffer {
    void* start = nullptr;
    size_t length = 0;
  };

  bool configure_format();
  bool init_mmap_buffers();

  std::string requested_path_;
  std::string active_path_;
  int width_;
  int height_;
  int fps_;
  int fd_ = -1;
  uint32_t pixfmt_ = 0;
  bool streaming_ = false;
  std::vector<MmapBuffer> buffers_;
};

}  // namespace evi
