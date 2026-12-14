#pragma once

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace evi {

enum class LogLevel { Debug = 0, Info = 1, Warn = 2, Error = 3 };

// 线程安全分级日志：支持文件大小轮转与内存环形缓存（供 LVGL 日志页实时显示）。
class Logger {
 public:
  static Logger& instance();

  void init(LogLevel level, const std::string& file_path = "",
            size_t max_bytes = 4 * 1024 * 1024, size_t ring_capacity = 200);
  void log(LogLevel level, const char* tag, const char* fmt, ...);
  std::vector<std::string> recent_lines(size_t max_count = 100) const;

 private:
  Logger() = default;
  ~Logger();
  void open_file_locked();
  void rotate_locked();

  mutable std::mutex mu_;
  std::atomic<int> level_{static_cast<int>(LogLevel::Info)};
  std::string file_path_;
  FILE* fp_ = nullptr;
  size_t written_bytes_ = 0;
  size_t max_bytes_ = 4 * 1024 * 1024;
  size_t ring_capacity_ = 200;
  std::deque<std::string> ring_;
};

}  // namespace evi

#define EVI_LOG_DEBUG(tag, ...) ::evi::Logger::instance().log(::evi::LogLevel::Debug, tag, __VA_ARGS__)
#define EVI_LOG_INFO(tag, ...) ::evi::Logger::instance().log(::evi::LogLevel::Info, tag, __VA_ARGS__)
#define EVI_LOG_WARN(tag, ...) ::evi::Logger::instance().log(::evi::LogLevel::Warn, tag, __VA_ARGS__)
#define EVI_LOG_ERROR(tag, ...) ::evi::Logger::instance().log(::evi::LogLevel::Error, tag, __VA_ARGS__)
