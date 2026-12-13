#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

#include <opencv2/core.hpp>

namespace evi {

// 不可变帧快照：发布后绝不原地修改 bgr，供 LVGL 预览与检测线程零拷贝共享。
struct FramePacket {
  uint64_t seq = 0;
  uint64_t capture_us = 0;
  cv::Mat bgr;
};

// 三槽引用计数最新帧槽：写线程高频发布不阻塞，读线程永远拿到最新完整帧。
class FrameSlot {
 public:
  void publish(cv::Mat bgr, uint64_t capture_us) {
    auto pkt = std::make_shared<FramePacket>();
    pkt->seq = seq_.fetch_add(1, std::memory_order_relaxed) + 1;
    pkt->capture_us = capture_us;
    pkt->bgr = std::move(bgr);
    std::lock_guard<std::mutex> lock(mu_);
    ring_[slot_idx_ % 3] = std::move(pkt);
    latest_ = ring_[slot_idx_ % 3];
    ++slot_idx_;
  }

  std::shared_ptr<const FramePacket> latest() const {
    std::lock_guard<std::mutex> lock(mu_);
    return latest_;
  }

  uint64_t seq() const { return seq_.load(std::memory_order_relaxed); }

 private:
  mutable std::mutex mu_;
  std::shared_ptr<const FramePacket> ring_[3];
  std::shared_ptr<const FramePacket> latest_;
  size_t slot_idx_ = 0;
  std::atomic<uint64_t> seq_{0};
};

}  // namespace evi
