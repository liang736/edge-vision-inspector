#include "core/inspection_engine.h"

#include <cstdio>

#include <nlohmann/json.hpp>
#include <opencv2/imgproc.hpp>

#include "common/clock.h"

namespace evi {

cv::Mat draw_overlay(const cv::Mat& src_bgr, const InspectionResult& result) {
  if (src_bgr.empty()) return cv::Mat();
  cv::Mat canvas;
  if (src_bgr.channels() == 1) {
    cv::cvtColor(src_bgr, canvas, cv::COLOR_GRAY2BGR);
  } else {
    canvas = src_bgr.clone();
  }

  const cv::Scalar green(46, 204, 113);
  const cv::Scalar red(60, 76, 231);
  const cv::Scalar cyan(235, 206, 135);

  for (const auto& item : result.items) {
    const cv::Scalar color = item.pass ? green : red;
    if (item.roi_box.width > 0 && item.roi_box.height > 0) {
      cv::rectangle(canvas, item.roi_box, color, 2);
      const std::string tag =
          item.name + (item.pass ? " OK" : " NG") + " (" + item.detail + ")";
      const int ty = item.roi_box.y > 18 ? item.roi_box.y - 6 : item.roi_box.y + 16;
      cv::putText(canvas, tag, cv::Point(item.roi_box.x + 2, ty),
                  cv::FONT_HERSHEY_SIMPLEX, 0.42, color, 1);
    }
    if (item.has_match_box) {
      cv::rectangle(canvas, item.match_box, cyan, 2);
    }
    if (item.has_marker) {
      cv::drawMarker(canvas,
                     cv::Point(static_cast<int>(item.marker_pt.x),
                               static_cast<int>(item.marker_pt.y)),
                     color, cv::MARKER_CROSS, 14, 2);
    }
  }

  // 左上角绘制 OK/NG 大字角标与推理耗时
  const cv::Scalar badge_col = result.pass ? green : red;
  cv::rectangle(canvas, cv::Rect(8, 8, 210, 34), cv::Scalar(18, 22, 30), -1);
  cv::rectangle(canvas, cv::Rect(8, 8, 210, 34), badge_col, 2);
  char header[64];
  std::snprintf(header, sizeof(header), "%s  %.1f ms",
                result.pass ? "PASS [OK]" : "FAIL [NG]", result.infer_ms);
  cv::putText(canvas, header, cv::Point(18, 31), cv::FONT_HERSHEY_SIMPLEX, 0.65,
              badge_col, 2);
  return canvas;
}

std::string serialize_details_json(const std::vector<RuleResult>& items) {
  nlohmann::json arr = nlohmann::json::array();
  for (const auto& it : items) {
    arr.push_back({
        {"name", it.name},
        {"type", it.type},
        {"pass", it.pass},
        {"value", it.measured_value},
        {"detail", it.detail},
    });
  }
  return arr.dump();
}

InspectionEngine::InspectionEngine() { register_builtin_rules(); }

InspectionResult InspectionEngine::evaluate(const Recipe& recipe,
                                            const cv::Mat& bgr) const {
  const uint64_t t0 = now_us();
  InspectionResult out;
  out.product_code = recipe.product_code;
  out.recipe_version = recipe.recipe_version;

  if (bgr.empty()) {
    out.pass = false;
    out.failure_reason = "empty_image";
    out.infer_ms = static_cast<double>(now_us() - t0) / 1000.0;
    return out;
  }

  bool all_pass = !recipe.checkpoints.empty();
  const auto& reg = RuleRegistry::instance();
  out.items.reserve(recipe.checkpoints.size());
  for (const auto& cp : recipe.checkpoints) {
    RuleResult r = reg.execute(bgr, cp);
    if (!r.pass) {
      all_pass = false;
      if (out.failure_reason.empty()) {
        out.failure_reason = cp.name + ": " + r.detail;
      }
    }
    out.items.push_back(std::move(r));
  }

  out.pass = all_pass;
  out.infer_ms = static_cast<double>(now_us() - t0) / 1000.0;
  out.annotated_bgr = draw_overlay(bgr, out);
  return out;
}

}  // namespace evi
