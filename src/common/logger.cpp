#include "common/logger.h"

#include <sys/stat.h>

#include <cstdarg>
#include <cstdio>

#include "common/clock.h"
#include "common/posix_fs.h"

namespace evi {
namespace {
const char* level_str(LogLevel lv) {
  switch (lv) {
    case LogLevel::Debug: return "DEBUG";
    case LogLevel::Info: return "INFO";
    case LogLevel::Warn: return "WARN";
    case LogLevel::Error: return "ERROR";
  }
  return "INFO";
}
}  // namespace

Logger& Logger::instance() {
  static Logger g;
  return g;
}

Logger::~Logger() {
  std::lock_guard<std::mutex> lock(mu_);
  if (fp_ != nullptr) {
    std::fclose(fp_);
    fp_ = nullptr;
  }
}

void Logger::open_file_locked() {
  if (fp_ != nullptr) {
    std::fclose(fp_);
    fp_ = nullptr;
  }
  written_bytes_ = 0;
  if (file_path_.empty()) return;
  fs::mkdir_p(fs::dirname(file_path_));
  fp_ = std::fopen(file_path_.c_str(), "a");
  struct stat st {};
  if (::stat(file_path_.c_str(), &st) == 0 && st.st_size > 0) {
    written_bytes_ = static_cast<size_t>(st.st_size);
  }
}

void Logger::init(LogLevel level, const std::string& file_path,
                  size_t max_bytes, size_t ring_capacity) {
  std::lock_guard<std::mutex> lock(mu_);
  level_.store(static_cast<int>(level), std::memory_order_relaxed);
  file_path_ = file_path;
  max_bytes_ = max_bytes > 4096 ? max_bytes : 4096;
  ring_capacity_ = ring_capacity > 10 ? ring_capacity : 10;
  open_file_locked();
}

void Logger::rotate_locked() {
  if (file_path_.empty() || written_bytes_ < max_bytes_) return;
  if (fp_ != nullptr) {
    std::fclose(fp_);
    fp_ = nullptr;
  }
  const std::string backup = file_path_ + ".1";
  ::rename(file_path_.c_str(), backup.c_str());
  open_file_locked();
}

void Logger::log(LogLevel level, const char* tag, const char* fmt, ...) {
  if (static_cast<int>(level) < level_.load(std::memory_order_relaxed)) return;

  char msg[1024];
  va_list ap;
  va_start(ap, fmt);
  std::vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);

  const std::string line = "[" + format_timestamp(wall_clock_ms()) + "][" +
                           level_str(level) + "][" + (tag ? tag : "app") + "] " +
                           msg;
  std::lock_guard<std::mutex> lock(mu_);
  ring_.push_back(line);
  while (ring_.size() > ring_capacity_) ring_.pop_front();

  std::fprintf(stderr, "%s\n", line.c_str());
  if (!file_path_.empty()) {
    if (fp_ == nullptr) open_file_locked();
    rotate_locked();
    if (fp_ != nullptr) {
      const size_t n = std::fwrite(line.data(), 1, line.size(), fp_);
      std::fputc('\n', fp_);
      std::fflush(fp_);
      written_bytes_ += n + 1;
    }
  }
}

std::vector<std::string> Logger::recent_lines(size_t max_count) const {
  std::lock_guard<std::mutex> lock(mu_);
  std::vector<std::string> out;
  const size_t n = ring_.size();
  const size_t start = (n > max_count) ? (n - max_count) : 0;
  out.reserve(n - start);
  for (size_t i = start; i < n; ++i) out.push_back(ring_[i]);
  return out;
}

}  // namespace evi
