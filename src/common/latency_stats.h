#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>

namespace evi {

struct LatencySnapshot {
  uint64_t count = 0;
  double avg_ms = 0.0;
  double p50_ms = 0.0;
  double p95_ms = 0.0;
  double max_ms = 0.0;
  double last_ms = 0.0;
};

// 滑动窗口耗时统计（默认保留最近 200 次样本，用于看板与 /api/status）。
class LatencyStats {
 public:
  explicit LatencyStats(size_t window = 200);
  void add_ms(double ms);
  LatencySnapshot snapshot() const;
  void reset();

 private:
  size_t window_;
  mutable std::mutex mu_;
  std::deque<double> samples_;
  uint64_t total_count_ = 0;
  double max_ms_ = 0.0;
  double last_ms_ = 0.0;
};

}  // namespace evi
