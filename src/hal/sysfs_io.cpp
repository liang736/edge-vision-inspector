#include "hal/sysfs_io.h"

#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <unistd.h>

#include <fstream>
#include <sstream>

#include "common/logger.h"
#include "common/posix_fs.h"

namespace evi {
namespace {
bool write_sysfs_val(const std::string& path, const char* val) {
  const int fd = ::open(path.c_str(), O_WRONLY | O_CLOEXEC);
  if (fd < 0) return false;
  const ssize_t n = ::write(fd, val, 1);
  ::close(fd);
  return n == 1;
}
}  // namespace

SysfsIoController::SysfsIoController(IoConfig cfg) : cfg_(std::move(cfg)) {}

SysfsIoController::~SysfsIoController() { stop(); }

std::string SysfsIoController::discover_gpio_keys_device() {
  std::ifstream ifs("/proc/bus/input/devices");
  if (!ifs.is_open()) return "";
  std::string line;
  bool in_gpio_keys = false;
  while (std::getline(ifs, line)) {
    if (line.empty()) {
      in_gpio_keys = false;
      continue;
    }
    if (line.find("gpio-keys") != std::string::npos ||
        line.find("gpio_keys") != std::string::npos) {
      in_gpio_keys = true;
    }
    if (in_gpio_keys && line.find("Handlers=") != std::string::npos) {
      std::istringstream iss(line.substr(line.find("Handlers=") + 9));
      std::string tok;
      while (iss >> tok) {
        if (tok.rfind("event", 0) == 0) {
          return "/dev/input/" + tok;
        }
      }
    }
  }
  return "";
}

void SysfsIoController::start(std::function<void()> on_key_trigger) {
  on_key_trigger_ = std::move(on_key_trigger);
  mock_mode_ = !fs::exists(cfg_.led_path) && !fs::exists(cfg_.buzzer_path);
  if (mock_mode_) {
    EVI_LOG_INFO("io", "未检测到 sysfs 外设路径，进入 mock 模式");
  } else {
    set_led(false);
    set_buzzer(false);
    EVI_LOG_INFO("io", "已启用 sysfs IO (led=%s, buzzer=%s)",
                 cfg_.led_path.c_str(), cfg_.buzzer_path.c_str());
  }

  const std::string kdev = (cfg_.key_device.empty() || cfg_.key_device == "auto")
                               ? discover_gpio_keys_device()
                               : cfg_.key_device;
  if (!kdev.empty()) {
    key_fd_ = ::open(kdev.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (key_fd_ >= 0) {
      stop_.store(false);
      key_thread_ = std::thread([this] { key_loop(); });
      EVI_LOG_INFO("io", "已监听实体按键 %s (code=%d)", kdev.c_str(), cfg_.key_code);
    }
  }
}

void SysfsIoController::stop() {
  stop_.store(true);
  if (key_thread_.joinable()) key_thread_.join();
  if (key_fd_ >= 0) {
    ::close(key_fd_);
    key_fd_ = -1;
  }
  set_led(false);
  set_buzzer(false);
}

void SysfsIoController::set_led(bool on) {
  std::lock_guard<std::mutex> lock(io_mu_);
  if (fs::exists(cfg_.led_path)) {
    write_sysfs_val(cfg_.led_path, on ? "1" : "0");
  }
}

void SysfsIoController::set_buzzer(bool on) {
  std::lock_guard<std::mutex> lock(io_mu_);
  if (fs::exists(cfg_.buzzer_path)) {
    write_sysfs_val(cfg_.buzzer_path, on ? "1" : "0");
  }
}

void SysfsIoController::on_inspection_result(bool pass) {
  if (pass) {
    consecutive_ng_.store(0, std::memory_order_relaxed);
    if (alarm_active_.exchange(false)) {
      set_led(false);
      set_buzzer(false);
    }
    return;
  }
  const int count = consecutive_ng_.fetch_add(1, std::memory_order_relaxed) + 1;
  if (count >= cfg_.ng_alarm_threshold) {
    alarm_active_.store(true, std::memory_order_relaxed);
    set_led(true);
    set_buzzer(true);
    EVI_LOG_WARN("io", "连续 NG=%d 触发声光告警", count);
  }
}

void SysfsIoController::silence_alarm() {
  if (alarm_active_.exchange(false)) {
    set_led(false);
    set_buzzer(false);
    EVI_LOG_INFO("io", "告警已手动消音");
  }
}

void SysfsIoController::key_loop() {
  struct pollfd pfd {};
  pfd.fd = key_fd_;
  pfd.events = POLLIN;
  while (!stop_.load()) {
    const int rc = ::poll(&pfd, 1, 200);
    if (rc <= 0) continue;
    struct input_event ev {};
    while (::read(key_fd_, &ev, sizeof(ev)) == static_cast<ssize_t>(sizeof(ev))) {
      if (ev.type == EV_KEY && ev.code == cfg_.key_code && ev.value == 1) {
        if (alarm_active_.load()) {
          silence_alarm();
        } else if (on_key_trigger_) {
          on_key_trigger_();
        }
      }
    }
  }
}

}  // namespace evi
