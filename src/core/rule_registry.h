#pragma once

#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <opencv2/core.hpp>

#include "core/recipe.h"

namespace evi {

struct RuleResult {
  std::string name;
  std::string type;
  bool pass = false;
  double measured_value = 0.0;
  std::string detail;
  cv::Rect roi_box;
  bool has_marker = false;
  cv::Point2f marker_pt;
  bool has_match_box = false;
  cv::Rect match_box;
};

using RuleFn = std::function<RuleResult(const cv::Mat& bgr, const CheckpointCfg& cfg)>;

// 插件式规则注册表：新增检测算法只需注册，不修改检测引擎主循环。
class RuleRegistry {
 public:
  static RuleRegistry& instance();

  void register_rule(const std::string& type, RuleFn fn);
  bool has_rule(const std::string& type) const;
  RuleResult execute(const cv::Mat& bgr, const CheckpointCfg& cfg) const;
  std::vector<std::string> list_types() const;

 private:
  RuleRegistry() = default;
  mutable std::mutex mu_;
  std::unordered_map<std::string, RuleFn> rules_;
};

// 注册全部 5 类内置 OpenCV 缺陷检测规则（幂等）。
void register_builtin_rules();

}  // namespace evi
