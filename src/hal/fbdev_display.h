#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "lvgl.h"

namespace evi {

// Linux Framebuffer (/dev/fb0) 与离屏内存帧缓冲统一显示驱动：
// - 板端自动通过 FBIOGET_VSCREENINFO 适配 RGB565(16bpp) / XRGB8888(32bpp)
// - WSL/CI 无 /dev/fb0 或 headless=true 时自动渲染到内存缓冲，支持导出 PNG 截图
class FbdevDisplay {
 public:
  FbdevDisplay(std::string fb_path = "/dev/fb0", int width = 1024,
               int height = 600, bool force_headless = false);
  ~FbdevDisplay();
  FbdevDisplay(const FbdevDisplay&) = delete;
  FbdevDisplay& operator=(const FbdevDisplay&) = delete;

  bool init();
  void close();

  bool is_headless() const { return headless_; }
  int width() const { return width_; }
  int height() const { return height_; }
  lv_disp_t* disp() const { return disp_; }

  // 将当前帧缓冲导出为 PNG（用于自动化冒烟测试与 README 截图）。
  bool save_png(const std::string& path) const;

 private:
  static void flush_cb(lv_disp_drv_t* drv, const lv_area_t* area,
                       lv_color_t* color_p);
  void flush(const lv_area_t* area, const lv_color_t* color_p);

  std::string fb_path_;
  int width_ = 1024;
  int height_ = 600;
  bool force_headless_ = false;
  bool headless_ = true;

  int fb_fd_ = -1;
  uint8_t* fb_mem_ = nullptr;
  size_t fb_map_size_ = 0;
  int bpp_ = 32;
  int line_length_ = 0;

  std::vector<uint8_t> shadow_bgra_;  // 离屏与截图共享缓冲 (width * height * 4)
  std::vector<lv_color_t> draw_buf1_;
  lv_disp_draw_buf_t lv_draw_buf_{};
  lv_disp_drv_t lv_disp_drv_{};
  lv_disp_t* disp_ = nullptr;
};

}  // namespace evi
