#include "hal/health_watchdog.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstring>

#include "common/clock.h"
#include "common/logger.h"
#include "common/posix_fs.h"

namespace evi {

HealthWatchdog::HealthWatchdog(HealthConfig cfg) : cfg_(std::move(cfg)) {}

HealthWatchdog::~HealthWatchdog() { stop(); }

int HealthWatchdog::register_thread(const std::string& name) {
  std::lock_guard<std::mutex> lock(mu_);
  const int id = static_cast<int>(slots_.size());
  slots_.push_back({name, now_ms()});
  return id;
}

void HealthWatchdog::beat(int thread_id) {
  std::lock_guard<std::mutex> lock(mu_);
  if (thread_id >= 0 && static_cast<size_t>(thread_id) < slots_.size()) {
    slots_[static_cast<size_t>(thread_id)].last_beat_ms = now_ms();
  }
}

bool HealthWatchdog::check_network_nonblocking() const {
  if (cfg_.gateway_ip.empty()) return false;
  // 优先检查板端无线/有线接口 operstate，避免纯内网无服务端口误判
  std::string state;
  if (fs::read_file("/sys/class/net/wlan0/operstate", state) &&
      state.find("up") != std::string::npos) {
    return true;
  }
  if (fs::read_file("/sys/class/net/eth0/operstate", state) &&
      state.find("up") != std::string::npos) {
    return true;
  }

  const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (fd < 0) return false;
  struct sockaddr_in addr {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(cfg_.gateway_port));
  if (::inet_pton(AF_INET, cfg_.gateway_ip.c_str(), &addr.sin_addr) != 1) {
    ::close(fd);
    return false;
  }
  const int rc = ::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr));
  bool ok = false;
  if (rc == 0) {
    ok = true;
  } else if (errno == EINPROGRESS) {
    struct pollfd pfd {};
    pfd.fd = fd;
    pfd.events = POLLOUT;
    if (::poll(&pfd, 1, 300) > 0) {
      int so_err = 0;
      socklen_t len = sizeof(so_err);
      if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &len) == 0) {
        // 收到 RST(ECONNREFUSED) 说明三层可达，仅该端口未监听
        ok = (so_err == 0 || so_err == ECONNREFUSED);
      }
    }
  }
  ::close(fd);
  return ok;
}

void HealthWatchdog::feed_watchdog() {
  if (wdt_fd_ >= 0) {
    const ssize_t n = ::write(wdt_fd_, "1", 1);
    (void)n;
  }
}

HealthStatus HealthWatchdog::check_once(uint64_t now_ms_override) {
  const uint64_t t = now_ms_override > 0 ? now_ms_override : now_ms();
  const int disk = fs::disk_usage_percent(cfg_.data_dir);
  const bool net = check_network_nonblocking();

  std::lock_guard<std::mutex> lock(mu_);
  bool alive = true;
  std::string stalled;
  for (const auto& slot : slots_) {
    if (t > slot.last_beat_ms && (t - slot.last_beat_ms) > cfg_.heartbeat_timeout_ms) {
      alive = false;
      stalled = slot.name;
      break;
    }
  }

  last_status_.disk_usage_pct = disk;
  last_status_.network_ok = net;
  last_status_.watchdog_enabled = wdt_real_;
  last_status_.all_threads_alive = alive;
  last_status_.stalled_thread = stalled;

  if (alive) {
    feed_watchdog();
    last_status_.feed_count++;
  } else {
    EVI_LOG_ERROR("wdt", "线程 [%s] 心跳超时，已停止喂狗！", stalled.c_str());
  }
  return last_status_;
}

HealthStatus HealthWatchdog::status() const {
  std::lock_guard<std::mutex> lock(mu_);
  return last_status_;
}

void HealthWatchdog::start() {
  if (!cfg_.watchdog_path.empty()) {
    wdt_fd_ = ::open(cfg_.watchdog_path.c_str(), O_WRONLY | O_CLOEXEC);
    if (wdt_fd_ >= 0) {
      wdt_real_ = true;
      EVI_LOG_INFO("wdt", "硬件看门狗已打开: %s", cfg_.watchdog_path.c_str());
    } else {
      EVI_LOG_INFO("wdt", "未打开硬件看门狗 (%s)，启用软件聚合心跳监控",
                   cfg_.watchdog_path.c_str());
    }
  }
  stop_.store(false);
  thread_ = std::thread([this] {
    while (!stop_.load()) {
      check_once();
      const uint64_t step = 200;
      uint64_t slept = 0;
      while (!stop_.load() && slept < cfg_.check_interval_ms) {
        std::this_thread::sleep_for(std::chrono::milliseconds(step));
        slept += step;
      }
    }
  });
}

void HealthWatchdog::stop() {
  stop_.store(true);
  if (thread_.joinable()) thread_.join();
  if (wdt_fd_ >= 0) {
    // magic close: 写入 'V' 通知内核安全关闭看门狗，避免正常退出触发板子复位
    const ssize_t n = ::write(wdt_fd_, "V", 1);
    (void)n;
    ::close(wdt_fd_);
    wdt_fd_ = -1;
    wdt_real_ = false;
  }
}

}  // namespace evi
