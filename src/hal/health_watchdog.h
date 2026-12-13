#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace evi {

struct HealthConfig {
  std::string data_dir = ".";
  std::string gateway_ip = "127.0.0.1";
  int gateway_port = 80;
  std::string watchdog_path = "/dev/watchdog";
  uint64_t check_interval_ms = 2000;
  uint64_t heartbeat_timeout_ms = 15000;
};

struct HealthStatus {
  int disk_usage_pct = 0;
  bool network_ok = false;
  bool watchdog_enabled = false;
  bool all_threads_alive = true;
  std::string stalled_thread;
  uint64_t feed_count = 0;
};

// 聚合式多路心跳看门狗与系统健康监控（全程 POSIX statvfs + 非阻塞 socket，零 popen）。
class HealthWatchdog {
 public:
  explicit HealthWatchdog(HealthConfig cfg = {});
  ~HealthWatchdog();
  HealthWatchdog(const HealthWatchdog&) = delete;
  HealthWatchdog& operator=(const HealthWatchdog&) = delete;

  // 注册需要监控心跳的关键线程，返回线程槽 ID。
  int register_thread(const std::string& name);
  void beat(int thread_id);

  void start();
  void stop();

  // 执行单次健康巡检与聚合喂狗判定（同时供单元测试直接调用）。
  HealthStatus check_once(uint64_t now_ms_override = 0);
  HealthStatus status() const;

 private:
  bool check_network_nonblocking() const;
  void feed_watchdog();

  HealthConfig cfg_;
  int wdt_fd_ = -1;
  bool wdt_real_ = false;

  struct ThreadSlot {
    std::string name;
    uint64_t last_beat_ms = 0;
  };
  mutable std::mutex mu_;
  std::vector<ThreadSlot> slots_;
  HealthStatus last_status_;

  std::atomic<bool> stop_{false};
  std::thread thread_;
};

}  // namespace evi
