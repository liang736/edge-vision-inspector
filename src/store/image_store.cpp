#include "store/image_store.h"

#include <cstdio>
#include <vector>

#include <opencv2/imgcodecs.hpp>

#include "common/posix_fs.h"

namespace evi {

bool ImageStore::should_save(const ImageSaveCfg& cfg, bool pass) {
  const uint64_t seq = counter_.fetch_add(1, std::memory_order_relaxed) + 1;
  if (cfg.policy == "all") return true;
  if (cfg.policy == "ng_only") return !pass;
  if (cfg.policy == "sampled") {
    if (!pass) return true;
    const uint64_t step = cfg.sample_interval > 0
                              ? static_cast<uint64_t>(cfg.sample_interval)
                              : 10ULL;
    return (seq % step) == 0;
  }
  return !pass;
}

std::string ImageStore::save_image(const ImageSaveCfg& cfg, const cv::Mat& bgr,
                                   const std::string& product_code, bool pass,
                                   uint64_t ts_ms) {
  if (bgr.empty() || !should_save(cfg, pass)) return "";
  const std::string sub = fs::join(cfg.root_dir, pass ? "ok" : "ng");
  if (!fs::mkdir_p(sub)) return "";
  const uint64_t seq = counter_.load(std::memory_order_relaxed);
  char filename[160];
  std::snprintf(filename, sizeof(filename), "%s_%llu_%llu_%s.jpg",
                product_code.c_str(), static_cast<unsigned long long>(ts_ms),
                static_cast<unsigned long long>(seq), pass ? "OK" : "NG");
  const std::string full = fs::join(sub, filename);
  std::vector<int> params = {cv::IMWRITE_JPEG_QUALITY, cfg.jpeg_quality};
  if (!cv::imwrite(full, bgr, params)) return "";
  return full;
}

}  // namespace evi
