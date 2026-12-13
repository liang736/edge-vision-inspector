#include "store/persist_worker.h"

#include <chrono>

#include "common/clock.h"
#include "common/logger.h"

namespace evi {

PersistWorker::PersistWorker(size_t max_queue)
    : max_queue_(max_queue > 0 ? max_queue : 1) {}

PersistWorker::~PersistWorker() { stop(); }

void PersistWorker::start(RecordStore* store, std::function<void()> heartbeat_cb) {
  std::lock_guard<std::mutex> lock(mu_);
  if (running_) return;
  store_ = store;
  heartbeat_cb_ = std::move(heartbeat_cb);
  stopping_ = false;
  running_ = true;
  last_beat_ms_.store(now_ms(), std::memory_order_relaxed);
  worker_ = std::thread([this] { loop(); });
}

void PersistWorker::stop() {
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!running_) return;
    stopping_ = true;
  }
  cv_.notify_all();
  if (worker_.joinable()) worker_.join();
  std::lock_guard<std::mutex> lock(mu_);
  running_ = false;
}

bool PersistWorker::enqueue(PersistJob job) {
  bool overflow = false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (queue_.size() >= max_queue_) {
      queue_.pop_front();
      dropped_.fetch_add(1, std::memory_order_relaxed);
      overflow = true;
    }
    queue_.push_back(std::move(job));
  }
  cv_.notify_one();
  return !overflow;
}

size_t PersistWorker::queue_depth() const {
  std::lock_guard<std::mutex> lock(mu_);
  return queue_.size();
}

void PersistWorker::loop() {
  for (;;) {
    PersistJob job;
    bool has_job = false;
    {
      std::unique_lock<std::mutex> lock(mu_);
      cv_.wait_for(lock, std::chrono::milliseconds(500),
                   [this] { return stopping_ || !queue_.empty(); });
      last_beat_ms_.store(now_ms(), std::memory_order_relaxed);
      if (heartbeat_cb_) heartbeat_cb_();
      if (stopping_ && queue_.empty()) return;
      if (!queue_.empty()) {
        job = std::move(queue_.front());
        queue_.pop_front();
        has_job = true;
      }
    }
    if (!has_job) continue;

    if (!job.image_bgr.empty()) {
      const std::string saved = img_store_.save_image(
          job.save_cfg, job.image_bgr, job.record.product_code, job.record.pass,
          job.record.ts_ms);
      if (!saved.empty()) job.record.image_path = saved;
    }
    if (store_ != nullptr) {
      std::string err;
      int64_t row_id = 0;
      if (!store_->insert(job.record, &row_id, err)) {
        EVI_LOG_WARN("persist", "SQLite 写入失败: %s", err.c_str());
      } else {
        written_.fetch_add(1, std::memory_order_relaxed);
      }
    }
    last_beat_ms_.store(now_ms(), std::memory_order_relaxed);
    if (heartbeat_cb_) heartbeat_cb_();
  }
}

}  // namespace evi
