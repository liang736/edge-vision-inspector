#pragma once

#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "core/recipe.h"
#include "core/rule_registry.h"

namespace evi {

struct InspectionResult {
  bool pass = false;
  std::string product_code;
  std::string recipe_version;
  std::string failure_reason;
  double infer_ms = 0.0;
  std::vector<RuleResult> items;
  cv::Mat annotated_bgr;
};

// 将每个检测点的 ROI 框、匹配框、质心与 OK/NG 总角标绘制到结果图上。
cv::Mat draw_overlay(const cv::Mat& src_bgr, const InspectionResult& result);

// 序列化各检测点明细为紧凑 JSON 字符串（供 SQLite 存储与详情页展示）。
std::string serialize_details_json(const std::vector<RuleResult>& items);

class InspectionEngine {
 public:
  InspectionEngine();
  InspectionResult evaluate(const Recipe& recipe, const cv::Mat& bgr) const;
};

}  // namespace evi
