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

  if (headless_) {
    shadow_bgra_.assign(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4, 0);
  }
  draw_buf1_.resize(static_cast<size_t>(width_) * 120);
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
  const int copy_w = x2 - x1 + 1;
  if (copy_w <= 0 || y2 < y1) return;

  if (!headless_ && fb_mem_ != nullptr) {
#if LV_COLOR_DEPTH == 16
    if (bpp_ == 16) {
      // 最快路径：LVGL 16-bit RGB565 与 /dev/fb0 16bpp 硬件 1:1 零转换行拷贝
      const size_t row_bytes = static_cast<size_t>(copy_w) * sizeof(uint16_t);
      for (int y = y1; y <= y2; ++y) {
        const lv_color_t* src_row = color_p + (y - area->y1) * src_w + (x1 - area->x1);
        uint8_t* dst = fb_mem_ + y * line_length_ + x1 * 2;
        std::memcpy(dst, src_row, row_bytes);
      }
      return;
    }
#endif
    for (int y = y1; y <= y2; ++y) {
      const lv_color_t* src_row = color_p + (y - area->y1) * src_w + (x1 - area->x1);
      uint8_t* dst = fb_mem_ + y * line_length_;
      if (bpp_ == 32) {
        uint8_t* d = dst + x1 * 4;
        for (int x = 0; x < copy_w; ++x) {
          const lv_color32_t c32 = {.full = lv_color_to32(src_row[x])};
          d[x * 4 + 0] = c32.ch.blue;
          d[x * 4 + 1] = c32.ch.green;
          d[x * 4 + 2] = c32.ch.red;
          d[x * 4 + 3] = 255;
        }
      } else if (bpp_ == 16) {
        auto* dst16 = reinterpret_cast<uint16_t*>(dst) + x1;
        for (int x = 0; x < copy_w; ++x) {
          dst16[x] = lv_color_to16(src_row[x]);
        }
      }
    }
    return;
  }

  // 离屏 headless 模式：仅在此时写入 shadow_bgra_ 供 save_png 导出
  if (shadow_bgra_.empty()) return;
  for (int y = y1; y <= y2; ++y) {
    const lv_color_t* src_row = color_p + (y - area->y1) * src_w + (x1 - area->x1);
    uint8_t* sh_row = shadow_bgra_.data() + (y * width_ + x1) * 4;
    for (int x = 0; x < copy_w; ++x) {
      const lv_color32_t c32 = {.full = lv_color_to32(src_row[x])};
      sh_row[x * 4 + 0] = c32.ch.blue;
      sh_row[x * 4 + 1] = c32.ch.green;
      sh_row[x * 4 + 2] = c32.ch.red;
      sh_row[x * 4 + 3] = 255;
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
