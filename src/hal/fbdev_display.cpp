#include "hal/fbdev_display.h"

#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstring>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "common/logger.h"
#include "common/posix_fs.h"

namespace evi {

FbdevDisplay::FbdevDisplay(std::string fb_path, int width, int height,
                           bool force_headless)
    : fb_path_(std::move(fb_path)),
      width_(width),
      height_(height),
      force_headless_(force_headless) {}

FbdevDisplay::~FbdevDisplay() { close(); }

bool FbdevDisplay::init() {
  headless_ = true;
  if (!force_headless_ && !fb_path_.empty()) {
    fb_fd_ = ::open(fb_path_.c_str(), O_RDWR | O_CLOEXEC);
    if (fb_fd_ >= 0) {
      struct fb_var_screeninfo vinfo {};
      struct fb_fix_screeninfo finfo {};
      if (::ioctl(fb_fd_, FBIOGET_VSCREENINFO, &vinfo) == 0 &&
          ::ioctl(fb_fd_, FBIOGET_FSCREENINFO, &finfo) == 0 &&
          vinfo.xres > 0 && vinfo.yres > 0) {
        width_ = static_cast<int>(vinfo.xres);
        height_ = static_cast<int>(vinfo.yres);
        bpp_ = static_cast<int>(vinfo.bits_per_pixel);
        line_length_ = static_cast<int>(finfo.line_length);
        fb_map_size_ = static_cast<size_t>(finfo.smem_len);
        void* p = ::mmap(nullptr, fb_map_size_, PROT_READ | PROT_WRITE,
                         MAP_SHARED, fb_fd_, 0);
        if (p != MAP_FAILED) {
          fb_mem_ = static_cast<uint8_t*>(p);
          headless_ = false;
          EVI_LOG_INFO("fbdev", "已打开 %s (%dx%d %dbpp stride=%d)",
                       fb_path_.c_str(), width_, height_, bpp_, line_length_);
        }
      }
      if (headless_) {
        ::close(fb_fd_);
        fb_fd_ = -1;
      }
    }
  }
  if (headless_) {
    bpp_ = 32;
    line_length_ = width_ * 4;
    EVI_LOG_INFO("fbdev", "运行在离屏内存缓冲模式 (%dx%d)", width_, height_);
  }

  shadow_bgra_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4, 0);
  draw_buf1_.resize(static_cast<size_t>(width_) * 100);
  lv_disp_draw_buf_init(&lv_draw_buf_, draw_buf1_.data(), nullptr,
                        static_cast<uint32_t>(draw_buf1_.size()));

  lv_disp_drv_init(&lv_disp_drv_);
  lv_disp_drv_.hor_res = static_cast<lv_coord_t>(width_);
  lv_disp_drv_.ver_res = static_cast<lv_coord_t>(height_);
  lv_disp_drv_.flush_cb = &FbdevDisplay::flush_cb;
  lv_disp_drv_.draw_buf = &lv_draw_buf_;
  lv_disp_drv_.user_data = this;
  disp_ = lv_disp_drv_register(&lv_disp_drv_);
  return disp_ != nullptr;
}

void FbdevDisplay::close() {
  if (fb_mem_ != nullptr) {
    ::munmap(fb_mem_, fb_map_size_);
    fb_mem_ = nullptr;
    fb_map_size_ = 0;
  }
  if (fb_fd_ >= 0) {
    ::close(fb_fd_);
    fb_fd_ = -1;
  }
}

void FbdevDisplay::flush_cb(lv_disp_drv_t* drv, const lv_area_t* area,
                            lv_color_t* color_p) {
  auto* self = static_cast<FbdevDisplay*>(drv->user_data);
  if (self != nullptr) self->flush(area, color_p);
  lv_disp_flush_ready(drv);
}

void FbdevDisplay::flush(const lv_area_t* area, const lv_color_t* color_p) {
  const int x1 = area->x1 < 0 ? 0 : area->x1;
  const int y1 = area->y1 < 0 ? 0 : area->y1;
  const int x2 = area->x2 >= width_ ? (width_ - 1) : area->x2;
  const int y2 = area->y2 >= height_ ? (height_ - 1) : area->y2;
  const int src_w = area->x2 - area->x1 + 1;

  for (int y = y1; y <= y2; ++y) {
    const lv_color_t* src_row = color_p + (y - area->y1) * src_w + (x1 - area->x1);
    uint8_t* sh_row = shadow_bgra_.data() + (y * width_ + x1) * 4;
    for (int x = x1; x <= x2; ++x) {
      const lv_color_t c = src_row[x - x1];
      sh_row[(x - x1) * 4 + 0] = c.ch.blue;
      sh_row[(x - x1) * 4 + 1] = c.ch.green;
      sh_row[(x - x1) * 4 + 2] = c.ch.red;
      sh_row[(x - x1) * 4 + 3] = 255;
    }

    if (!headless_ && fb_mem_ != nullptr) {
      uint8_t* dst = fb_mem_ + y * line_length_;
      if (bpp_ == 32) {
        std::memcpy(dst + x1 * 4, sh_row, static_cast<size_t>(x2 - x1 + 1) * 4);
      } else if (bpp_ == 16) {
        auto* dst16 = reinterpret_cast<uint16_t*>(dst) + x1;
        for (int x = x1; x <= x2; ++x) {
          const lv_color_t c = src_row[x - x1];
          const uint16_t r5 = static_cast<uint16_t>((c.ch.red >> 3) & 0x1F);
          const uint16_t g6 = static_cast<uint16_t>((c.ch.green >> 2) & 0x3F);
          const uint16_t b5 = static_cast<uint16_t>((c.ch.blue >> 3) & 0x1F);
          dst16[x - x1] = static_cast<uint16_t>((r5 << 11) | (g6 << 5) | b5);
        }
      }
    }
  }
}

bool FbdevDisplay::save_png(const std::string& path) const {
  if (shadow_bgra_.empty()) return false;
  fs::mkdir_p(fs::dirname(path));
  cv::Mat bgra(height_, width_, CV_8UC4, const_cast<uint8_t*>(shadow_bgra_.data()));
  cv::Mat bgr;
  cv::cvtColor(bgra, bgr, cv::COLOR_BGRA2BGR);
  return cv::imwrite(path, bgr);
}

}  // namespace evi
