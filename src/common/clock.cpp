#include "common/clock.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>

namespace evi {
namespace {
std::atomic<int64_t> g_wall_offset_ms{0};
}  // namespace

uint64_t now_us() {
  using namespace std::chrono;
  return static_cast<uint64_t>(
      duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count());
}

uint64_t now_ms() { return now_us() / 1000ULL; }

uint64_t wall_clock_ms() {
  using namespace std::chrono;
  const int64_t base =
      duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
  const int64_t adjusted = base + g_wall_offset_ms.load(std::memory_order_relaxed);
  return adjusted > 0 ? static_cast<uint64_t>(adjusted) : 0ULL;
}

void set_wall_clock_offset_ms(int64_t offset_ms) {
  g_wall_offset_ms.store(offset_ms, std::memory_order_relaxed);
}

void sync_wall_clock_ms(uint64_t target_epoch_ms) {
  using namespace std::chrono;
  const int64_t raw_base =
      duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
  const int64_t offset = static_cast<int64_t>(target_epoch_ms) - raw_base;
  g_wall_offset_ms.store(offset, std::memory_order_relaxed);
}

std::string format_timestamp(uint64_t epoch_ms) {
  const std::time_t secs = static_cast<std::time_t>(epoch_ms / 1000ULL);
  struct tm tm_buf {};
  localtime_r(&secs, &tm_buf);
  char buf[80];
  std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
                tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
  return std::string(buf);
}

}  // namespace evi
