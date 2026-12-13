#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#include <opencv2/core.hpp>

#include "core/recipe.h"
#include "store/image_store.h"
#include "store/record_store.h"

namespace evi {

struct PersistJob {
  InspectionRecord record;
  ImageSaveCfg save_cfg;
  cv::Mat image_bgr;
};

// 异步持久化单写线程：将 JPEG 编码写盘与 SQLite WAL 入库彻底移出检测快路径。
// 队列满（默认 64）时丢弃最旧任务并计数，绝不反压阻塞推理。
class PersistWorker {
 public:
  explicit PersistWorker(size_t max_queue = 64);
  ~PersistWorker();
  PersistWorker(const PersistWorker&) = delete;
  PersistWorker& operator=(const PersistWorker&) = delete;

  void start(RecordStore* store, std::function<void()> heartbeat_cb = {});
  void stop();

  // 非阻塞投递；若队满则淘汰最旧一条并返回 false（同时递增 dropped_count）。
  bool enqueue(PersistJob job);

  size_t queue_depth() const;
  uint64_t written_count() const { return written_.load(std::memory_order_relaxed); }
  uint64_t dropped_count() const { return dropped_.load(std::memory_order_relaxed); }
  uint64_t last_beat_ms() const { return last_beat_ms_.load(std::memory_order_relaxed); }

 private:
  void loop();

  size_t max_queue_;
  RecordStore* store_ = nullptr;
  ImageStore img_store_;
  std::function<void()> heartbeat_cb_;

  mutable std::mutex mu_;
  std::condition_variable cv_;
  std::deque<PersistJob> queue_;
  std::thread worker_;
  bool running_ = false;
  bool stopping_ = false;

  std::atomic<uint64_t> written_{0};
  std::atomic<uint64_t> dropped_{0};
  std::atomic<uint64_t> last_beat_ms_{0};
};

}  // namespace evi
