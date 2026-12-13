#pragma once

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace evi {

struct IoConfig {
  std::string led_path = "/sys/class/leds/sys-led/brightness";
  std::string buzzer_path = "/sys/class/leds/beep/brightness";
  std::string key_device = "auto";  // 自动扫描 /proc/bus/input/devices 的 gpio-keys
  int key_code = 114;               // 正点原子 ALPHA KEY0
  int ng_alarm_threshold = 3;       // 连续 NG 达到阈值触发声光告警
};

// Linux sysfs LED/蜂鸣器与 evdev 按键控制器（无硬件节点时自动降级 mock）。
class SysfsIoController {
 public:
  explicit SysfsIoController(IoConfig cfg = {});
  ~SysfsIoController();
  SysfsIoController(const SysfsIoController&) = delete;
  SysfsIoController& operator=(const SysfsIoController&) = delete;

  void start(std::function<void()> on_key_trigger = {});
  void stop();

  // 上报单次检测结果：OK 清零连续 NG 并熄灭告警；连续 NG 达阈值点亮 LED 并蜂鸣。
  void on_inspection_result(bool pass);
  void silence_alarm();

  bool alarm_active() const { return alarm_active_.load(std::memory_order_relaxed); }
  int consecutive_ng() const { return consecutive_ng_.load(std::memory_order_relaxed); }
  bool mock_mode() const { return mock_mode_; }

  static std::string discover_gpio_keys_device();

 private:
  void set_led(bool on);
  void set_buzzer(bool on);
  void key_loop();

  IoConfig cfg_;
  bool mock_mode_ = true;
  int key_fd_ = -1;
  std::function<void()> on_key_trigger_;
  std::atomic<bool> stop_{false};
  std::atomic<bool> alarm_active_{false};
  std::atomic<int> consecutive_ng_{0};
  std::thread key_thread_;
  std::mutex io_mu_;
};

}  // namespace evi
