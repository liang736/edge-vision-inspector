#pragma once

#include <string>

#include "lvgl.h"

namespace evi {

// Linux evdev 电容触摸屏驱动：自动扫描 /proc/bus/input/devices 绑定触摸屏，
// 支持单点 ABS_X/ABS_Y 与多点 ABS_MT_POSITION_X/Y，自动映射至屏幕分辨率。
class EvdevTouch {
 public:
  EvdevTouch(std::string device_path = "auto", int screen_w = 1024,
             int screen_h = 600);
  ~EvdevTouch();
  EvdevTouch(const EvdevTouch&) = delete;
  EvdevTouch& operator=(const EvdevTouch&) = delete;

  bool init();
  void close();

  // 供单元测试或自动化演示注入虚拟点击事件。
  void inject_touch(int x, int y, bool pressed);

  static std::string discover_touch_device();

 private:
  static void read_cb(lv_indev_drv_t* drv, lv_indev_data_t* data);
  void poll_events();

  std::string requested_path_;
  int screen_w_ = 1024;
  int screen_h_ = 600;
  int fd_ = -1;

  int min_x_ = 0, max_x_ = 1023;
  int min_y_ = 0, max_y_ = 599;
  int last_x_ = 0;
  int last_y_ = 0;
  int current_slot_ = 0;
  bool pressed_ = false;

  lv_indev_drv_t indev_drv_{};
  lv_indev_t* indev_ = nullptr;
};

}  // namespace evi
