#include "core/rules.h"

#include <sys/stat.h>

#include <cmath>
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace evi {
namespace {

double param_or(const CheckpointCfg& cfg, const std::string& key, double def) {
  const auto it = cfg.params.find(key);
  return it != cfg.params.end() ? it->second : def;
}

// 统一安全校验图像与 ROI，防止 OpenCV cv::Exception 崩溃。
bool resolve_roi(const cv::Mat& bgr, const CheckpointCfg& cfg, cv::Rect& roi,
                 std::string& err) {
  if (bgr.empty()) {
    err = "输入图像为空";
    return false;
  }
  if (cfg.roi.w == 0 && cfg.roi.h == 0) {
    roi = cv::Rect(0, 0, bgr.cols, bgr.rows);
    return true;
  }
  if (cfg.roi.x < 0 || cfg.roi.y < 0 || cfg.roi.w <= 0 || cfg.roi.h <= 0 ||
      cfg.roi.x + cfg.roi.w > bgr.cols || cfg.roi.y + cfg.roi.h > bgr.rows) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "ROI [%d,%d,%d,%d] 超出图像范围 %dx%d",
                  cfg.roi.x, cfg.roi.y, cfg.roi.w, cfg.roi.h, bgr.cols, bgr.rows);
    err = buf;
    return false;
  }
  roi = cv::Rect(cfg.roi.x, cfg.roi.y, cfg.roi.w, cfg.roi.h);
  return true;
}

cv::Mat to_gray(const cv::Mat& src) {
  if (src.channels() == 1) return src;
  cv::Mat gray;
  cv::cvtColor(src, gray, cv::COLOR_BGR2GRAY);
  return gray;
}

// 缓存已加载的模板图（按 mtime + size 自动检测磁盘变更并热重载）。
bool load_template_gray(const std::string& path, cv::Mat& out) {
  struct CachedTemplate {
    time_t mtime = 0;
    off_t size = 0;
    cv::Mat img;
  };
  struct stat st {};
  if (::stat(path.c_str(), &st) != 0) return false;

  static std::mutex mu;
  static std::unordered_map<std::string, CachedTemplate> cache;
  std::lock_guard<std::mutex> lock(mu);
  const auto it = cache.find(path);
  if (it != cache.end() && it->second.mtime == st.st_mtime &&
      it->second.size == st.st_size) {
    out = it->second.img;
    return true;
  }
  cv::Mat img = cv::imread(path, cv::IMREAD_GRAYSCALE);
  if (img.empty()) return false;
  cache[path] = {st.st_mtime, st.st_size, img};
  out = img;
  return true;
}

}  // namespace

RuleResult eval_mean_gray(const cv::Mat& bgr, const CheckpointCfg& cfg) {
  RuleResult res;
  res.name = cfg.name;
  res.type = cfg.type;
  std::string err;
  if (!resolve_roi(bgr, cfg, res.roi_box, err)) {
    res.detail = err;
    return res;
  }
  const cv::Mat gray = to_gray(bgr(res.roi_box));
  const double mean_val = cv::mean(gray)[0];
  const double min_v = param_or(cfg, "min", 0.0);
  const double max_v = param_or(cfg, "max", 255.0);
  res.measured_value = mean_val;
  res.pass = (mean_val >= min_v && mean_val <= max_v);
  char buf[128];
  std::snprintf(buf, sizeof(buf), "mean=%.1f range=[%.1f,%.1f]", mean_val, min_v, max_v);
  res.detail = buf;
  return res;
}

RuleResult eval_template_match(const cv::Mat& bgr, const CheckpointCfg& cfg) {
  RuleResult res;
  res.name = cfg.name;
  res.type = cfg.type;
  std::string err;
  if (!resolve_roi(bgr, cfg, res.roi_box, err)) {
    res.detail = err;
    return res;
  }
  if (cfg.template_path.empty()) {
    res.detail = "未配置 template_path";
    return res;
  }
  cv::Mat tpl;
  if (!load_template_gray(cfg.template_path, tpl)) {
    res.detail = "无法加载模板图: " + cfg.template_path;
    return res;
  }
  const cv::Mat gray = to_gray(bgr(res.roi_box));
  if (tpl.cols > gray.cols || tpl.rows > gray.rows) {
    char buf[160];
    std::snprintf(buf, sizeof(buf), "模板尺寸(%dx%d)大于ROI(%dx%d)",
                  tpl.cols, tpl.rows, gray.cols, gray.rows);
    res.detail = buf;
    return res;
  }
  cv::Mat heat;
  cv::matchTemplate(gray, tpl, heat, cv::TM_CCOEFF_NORMED);
  double max_val = 0.0;
  cv::Point max_loc;
  cv::minMaxLoc(heat, nullptr, &max_val, nullptr, &max_loc);

  const double min_score = param_or(cfg, "min_score", 0.75);
  res.measured_value = max_val;
  res.pass = (max_val >= min_score);
  res.has_match_box = true;
  res.match_box = cv::Rect(res.roi_box.x + max_loc.x, res.roi_box.y + max_loc.y,
                           tpl.cols, tpl.rows);
  char buf[128];
  std::snprintf(buf, sizeof(buf), "score=%.3f min=%.3f", max_val, min_score);
  res.detail = buf;
  return res;
}

RuleResult eval_color_area(const cv::Mat& bgr, const CheckpointCfg& cfg) {
  RuleResult res;
  res.name = cfg.name;
  res.type = cfg.type;
  std::string err;
  if (!resolve_roi(bgr, cfg, res.roi_box, err)) {
    res.detail = err;
    return res;
  }
  cv::Mat roi_bgr = bgr(res.roi_box);
  if (roi_bgr.channels() == 1) {
    cv::cvtColor(roi_bgr, roi_bgr, cv::COLOR_GRAY2BGR);
  }
  cv::Mat hsv, mask;
  cv::cvtColor(roi_bgr, hsv, cv::COLOR_BGR2HSV);
  const cv::Scalar lower(param_or(cfg, "h_min", 0.0), param_or(cfg, "s_min", 0.0),
                         param_or(cfg, "v_min", 0.0));
  const cv::Scalar upper(param_or(cfg, "h_max", 180.0), param_or(cfg, "s_max", 255.0),
                         param_or(cfg, "v_max", 255.0));
  cv::inRange(hsv, lower, upper, mask);

  const double non_zero = static_cast<double>(cv::countNonZero(mask));
  const double total = static_cast<double>(mask.rows * mask.cols);
  const double ratio = total > 0.0 ? (non_zero / total) : 0.0;
  const double min_ratio = param_or(cfg, "min_ratio", 0.1);
  const double max_ratio = param_or(cfg, "max_ratio", 1.0);
  res.measured_value = ratio;
  res.pass = (ratio >= min_ratio && ratio <= max_ratio);
  char buf[128];
  std::snprintf(buf, sizeof(buf), "ratio=%.3f range=[%.3f,%.3f]", ratio, min_ratio,
                max_ratio);
  res.detail = buf;
  return res;
}

RuleResult eval_edge_contour(const cv::Mat& bgr, const CheckpointCfg& cfg) {
  RuleResult res;
  res.name = cfg.name;
  res.type = cfg.type;
  std::string err;
  if (!resolve_roi(bgr, cfg, res.roi_box, err)) {
    res.detail = err;
    return res;
  }
  const cv::Mat gray = to_gray(bgr(res.roi_box));
  cv::Mat blurred, edges;
  cv::GaussianBlur(gray, blurred, cv::Size(3, 3), 0.0);
  cv::Canny(blurred, edges, param_or(cfg, "canny_low", 50.0),
            param_or(cfg, "canny_high", 150.0));

  std::vector<std::vector<cv::Point>> contours;
  cv::findContours(edges, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
  const double min_area = param_or(cfg, "min_area", 50.0);
  int valid_count = 0;
  for (const auto& c : contours) {
    if (cv::contourArea(c) >= min_area) ++valid_count;
  }
  const int min_c = static_cast<int>(param_or(cfg, "min_contours", 1.0));
  const int max_c = static_cast<int>(param_or(cfg, "max_contours", 1000.0));
  res.measured_value = static_cast<double>(valid_count);
  res.pass = (valid_count >= min_c && valid_count <= max_c);
  char buf[128];
  std::snprintf(buf, sizeof(buf), "contours=%d range=[%d,%d]", valid_count, min_c,
                max_c);
  res.detail = buf;
  return res;
}

RuleResult eval_position_offset(const cv::Mat& bgr, const CheckpointCfg& cfg) {
  RuleResult res;
  res.name = cfg.name;
  res.type = cfg.type;
  std::string err;
  if (!resolve_roi(bgr, cfg, res.roi_box, err)) {
    res.detail = err;
    return res;
  }
  const cv::Mat gray = to_gray(bgr(res.roi_box));
  const double thresh = param_or(cfg, "thresh", 128.0);
  const bool invert = param_or(cfg, "invert", 0.0) > 0.5;
  cv::Mat bin;
  cv::threshold(gray, bin, thresh, 255,
                invert ? cv::THRESH_BINARY_INV : cv::THRESH_BINARY);
  const cv::Moments m = cv::moments(bin, true);
  if (m.m00 < 1.0) {
    res.detail = "未检测到目标前景像素";
    return res;
  }
  const double cx = static_cast<double>(res.roi_box.x) + (m.m10 / m.m00);
  const double cy = static_cast<double>(res.roi_box.y) + (m.m01 / m.m00);
  const double ref_x =
      param_or(cfg, "ref_x", res.roi_box.x + res.roi_box.width * 0.5);
  const double ref_y =
      param_or(cfg, "ref_y", res.roi_box.y + res.roi_box.height * 0.5);
  const double dist = std::hypot(cx - ref_x, cy - ref_y);
  const double max_offset = param_or(cfg, "max_offset_px", 30.0);

  res.measured_value = dist;
  res.pass = (dist <= max_offset);
  res.has_marker = true;
  res.marker_pt = cv::Point2f(static_cast<float>(cx), static_cast<float>(cy));
  char buf[128];
  std::snprintf(buf, sizeof(buf), "offset=%.1fpx max=%.1fpx", dist, max_offset);
  res.detail = buf;
  return res;
}

void register_builtin_rules() {
  static std::once_flag flag;
  std::call_once(flag, [] {
    auto& reg = RuleRegistry::instance();
    reg.register_rule("mean_gray", eval_mean_gray);
    reg.register_rule("template_match", eval_template_match);
    reg.register_rule("color_area", eval_color_area);
    reg.register_rule("edge_contour", eval_edge_contour);
    reg.register_rule("position_offset", eval_position_offset);
  });
}

}  // namespace evi
