#include "common/latency_stats.h"

#include <algorithm>
#include <vector>

namespace evi {

LatencyStats::LatencyStats(size_t window) : window_(window > 0 ? window : 1) {}

void LatencyStats::add_ms(double ms) {
  std::lock_guard<std::mutex> lock(mu_);
  ++total_count_;
  last_ms_ = ms;
  if (ms > max_ms_) max_ms_ = ms;
  samples_.push_back(ms);
  while (samples_.size() > window_) samples_.pop_front();
}

LatencySnapshot LatencyStats::snapshot() const {
  std::lock_guard<std::mutex> lock(mu_);
  LatencySnapshot s;
  s.count = total_count_;
  s.max_ms = max_ms_;
  s.last_ms = last_ms_;
  if (samples_.empty()) return s;

  std::vector<double> sorted(samples_.begin(), samples_.end());
  double sum = 0.0;
  for (double v : sorted) sum += v;
  s.avg_ms = sum / static_cast<double>(sorted.size());
  std::sort(sorted.begin(), sorted.end());

  auto pct = [&sorted](double p) {
    const size_t idx = static_cast<size_t>(p * static_cast<double>(sorted.size() - 1));
    return sorted[idx];
  };
  s.p50_ms = pct(0.50);
  s.p95_ms = pct(0.95);
  return s;
}

void LatencyStats::reset() {
  std::lock_guard<std::mutex> lock(mu_);
  samples_.clear();
  total_count_ = 0;
  max_ms_ = 0.0;
  last_ms_ = 0.0;
}

}  // namespace evi
