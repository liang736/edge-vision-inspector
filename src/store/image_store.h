#pragma once

#include <atomic>
#include <cstdint>
#include <string>

#include <opencv2/core.hpp>

#include "core/recipe.h"

namespace evi {

// 按配方存图策略（all / ng_only / sampled）将结果图保存为 JPEG。
class ImageStore {
 public:
  bool should_save(const ImageSaveCfg& cfg, bool pass);
  std::string save_image(const ImageSaveCfg& cfg, const cv::Mat& bgr,
                         const std::string& product_code, bool pass,
                         uint64_t ts_ms);

 private:
  std::atomic<uint64_t> counter_{0};
};

}  // namespace evi
