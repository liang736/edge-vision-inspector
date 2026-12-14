#include "hal/evdev_input.h"

#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstdint>
#include <fstream>
#include <sstream>

#include "common/logger.h"

namespace evi {
namespace {
bool has_touch_caps(const std::string& dev) {
  const int fd = ::open(dev.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) return false;
  constexpr size_t kBitsPerLong = 8 * sizeof(unsigned long);
  unsigned long abs_bits[(ABS_MAX + kBitsPerLong) / kBitsPerLong] = {};
  bool ok = false;
  if (::ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(abs_bits)), abs_bits) >= 0) {
    auto test_bit = [&](int bit) {
      return (abs_bits[static_cast<size_t>(bit) / kBitsPerLong] &
              (1UL << (static_cast<size_t>(bit) % kBitsPerLong))) != 0;
    };
    ok = (test_bit(ABS_MT_POSITION_X) && test_bit(ABS_MT_POSITION_Y)) ||
         (test_bit(ABS_X) && test_bit(ABS_Y));
  }
  ::close(fd);
  return ok;
}
}  // namespace

EvdevTouch::EvdevTouch(std::string device_path, int screen_w, int screen_h)
    : requested_path_(std::move(device_path)),
      screen_w_(screen_w),
      screen_h_(screen_h),
      max_x_(screen_w > 1 ? screen_w - 1 : 1),
      max_y_(screen_h > 1 ? screen_h - 1 : 1) {}

EvdevTouch::~EvdevTouch() { close(); }

std::string EvdevTouch::discover_touch_device() {
  for (int i = 0; i < 8; ++i) {
    const std::string dev = "/dev/input/event" + std::to_string(i);
    if (has_touch_caps(dev)) return dev;
  }
  return "";
}

bool EvdevTouch::init() {
  const std::string dev = (requested_path_.empty() || requested_path_ == "auto")
                              ? discover_touch_device()
                              : requested_path_;
  if (!dev.empty()) {
    fd_ = ::open(dev.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd_ >= 0) {
      struct input_absinfo abs_x {}, abs_y {};
      if (::ioctl(fd_, EVIOCGABS(ABS_MT_POSITION_X), &abs_x) == 0 &&
          ::ioctl(fd_, EVIOCGABS(ABS_MT_POSITION_Y), &abs_y) == 0 &&
          abs_x.maximum > abs_x.minimum && abs_y.maximum > abs_y.minimum) {
        min_x_ = abs_x.minimum;
        max_x_ = abs_x.maximum;
        min_y_ = abs_y.minimum;
        max_y_ = abs_y.maximum;
      } else if (::ioctl(fd_, EVIOCGABS(ABS_X), &abs_x) == 0 &&
                 ::ioctl(fd_, EVIOCGABS(ABS_Y), &abs_y) == 0 &&
                 abs_x.maximum > abs_x.minimum && abs_y.maximum > abs_y.minimum) {
        min_x_ = abs_x.minimum;
        max_x_ = abs_x.maximum;
        min_y_ = abs_y.minimum;
        max_y_ = abs_y.maximum;
      }
      EVI_LOG_INFO("evdev", "已绑定电容触屏 %s (x=%d..%d y=%d..%d)", dev.c_str(),
                   min_x_, max_x_, min_y_, max_y_);
    }
  }

  lv_indev_drv_init(&indev_drv_);
  indev_drv_.type = LV_INDEV_TYPE_POINTER;
  indev_drv_.read_cb = &EvdevTouch::read_cb;
  indev_drv_.user_data = this;
  indev_ = lv_indev_drv_register(&indev_drv_);
  return indev_ != nullptr;
}

void EvdevTouch::close() {
  if (fd_ >= 0) {
    ::close(fd_);
    fd_ = -1;
  }
}

void EvdevTouch::inject_touch(int x, int y, bool pressed) {
  last_x_ = x;
  last_y_ = y;
  pressed_ = pressed;
}

void EvdevTouch::poll_events() {
  if (fd_ < 0) return;
  struct input_event ev {};
  auto scale = [](int v, int lo, int hi, int dst) {
    if (hi <= lo) return v;
    int s = (v - lo) * dst / (hi - lo);
    if (s < 0) s = 0;
    if (s >= dst) s = dst - 1;
    return s;
  };
  while (::read(fd_, &ev, sizeof(ev)) == static_cast<ssize_t>(sizeof(ev))) {
    if (ev.type == EV_ABS) {
      if (ev.code == ABS_MT_SLOT) {
        current_slot_ = ev.value;
      } else if (ev.code == ABS_MT_POSITION_X && current_slot_ == 0) {
        last_x_ = scale(ev.value, min_x_, max_x_, screen_w_);
      } else if (ev.code == ABS_MT_POSITION_Y && current_slot_ == 0) {
        last_y_ = scale(ev.value, min_y_, max_y_, screen_h_);
      } else if (ev.code == ABS_MT_TRACKING_ID && current_slot_ == 0) {
        pressed_ = (ev.value >= 0);
      } else if (ev.code == ABS_X) {
        last_x_ = scale(ev.value, min_x_, max_x_, screen_w_);
      } else if (ev.code == ABS_Y) {
        last_y_ = scale(ev.value, min_y_, max_y_, screen_h_);
      }
    } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
      pressed_ = (ev.value != 0);
    }
  }
}

void EvdevTouch::read_cb(lv_indev_drv_t* drv, lv_indev_data_t* data) {
  auto* self = static_cast<EvdevTouch*>(drv->user_data);
  if (self == nullptr) return;
  self->poll_events();
  data->point.x = static_cast<lv_coord_t>(self->last_x_);
  data->point.y = static_cast<lv_coord_t>(self->last_y_);
  data->state = self->pressed_ ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

}  // namespace evi
