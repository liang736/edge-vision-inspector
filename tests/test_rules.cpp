#include <cstdio>
#include <string>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "common/posix_fs.h"
#include "core/inspection_engine.h"
#include "core/recipe.h"
#include "test_assert.h"

namespace {

cv::Mat make_pcb(int dx, int dy, bool dark, bool gray_mask, bool no_logo) {
  cv::Mat img(480, 640, CV_8UC3, cv::Scalar(40, 120, 45));
  if (gray_mask) {
    cv::rectangle(img, cv::Rect(40, 40, 560, 400), cv::Scalar(110, 110, 115), -1);
  }
  if (dark) img *= 0.2;
  cv::rectangle(img, cv::Rect(60, 50, 520, 380), cv::Scalar(235, 235, 235), 3);
  const int cx = 320 + dx;
  const int cy = 240 + dy;
  cv::rectangle(img, cv::Rect(cx - 45, cy - 30, 90, 60), cv::Scalar(240, 240, 240), -1);
  if (!no_logo) {
    cv::rectangle(img, cv::Rect(110, 90, 80, 50), cv::Scalar(245, 245, 245), -1);
    cv::rectangle(img, cv::Rect(122, 102, 56, 26), cv::Scalar(30, 30, 30), 3);
    cv::line(img, cv::Point(122, 102), cv::Point(178, 128), cv::Scalar(30, 30, 30), 2);
  }
  return img;
}

}  // namespace

int main() {
  const std::string tmp = "/tmp/evi_test_rules";
  evi::fs::mkdir_p(tmp);
  const cv::Mat ok_img = make_pcb(0, 0, false, false, false);
  const std::string tpl_path = tmp + "/logo.png";
  cv::imwrite(tpl_path, ok_img(cv::Rect(110, 90, 80, 50)));

  // 1. 配方解析校验（非法配方应返回 false）
  evi::Recipe bad;
  std::string err;
  EVI_CHECK(!evi::parse_recipe_json("{\"checkpoints\":[]}", bad, err));

  // 2. 构造完整 5 规则配方
  evi::Recipe r;
  r.product_code = "PCB-TEST";
  r.recipe_version = "1.0.0";
  r.checkpoints = {
      {"mean_ok", "mean_gray", {40, 40, 560, 400}, "", {{"min", 65}, {"max", 200}}},
      {"logo_ok", "template_match", {90, 70, 140, 100}, tpl_path, {{"min_score", 0.8}}},
      {"green_ok",
       "color_area",
       {50, 50, 540, 380},
       "",
       {{"h_min", 35},
        {"h_max", 90},
        {"s_min", 40},
        {"s_max", 255},
        {"v_min", 40},
        {"v_max", 255},
        {"min_ratio", 0.45},
        {"max_ratio", 0.98}}},
      {"edge_ok",
       "edge_contour",
       {50, 40, 540, 400},
       "",
       {{"canny_low", 50}, {"canny_high", 150}, {"min_contours", 1}, {"min_area", 80}}},
      {"pos_ok",
       "position_offset",
       {200, 140, 240, 200},
       "",
       {{"thresh", 180}, {"ref_x", 320}, {"ref_y", 240}, {"max_offset_px", 20}}},
  };

  evi::InspectionEngine engine;
  const auto res_ok = engine.evaluate(r, ok_img);
  EVI_CHECK(res_ok.pass);
  EVI_CHECK(res_ok.items.size() == 5);
  EVI_CHECK(!res_ok.annotated_bgr.empty());
  EVI_CHECK(res_ok.annotated_bgr.size() == ok_img.size());

  // 3. 逐类缺陷触发 NG
  EVI_CHECK(!engine.evaluate(r, make_pcb(0, 0, true, false, false)).pass);   // mean_gray NG
  EVI_CHECK(!engine.evaluate(r, make_pcb(0, 0, false, true, false)).pass);   // color_area NG
  EVI_CHECK(!engine.evaluate(r, make_pcb(0, 0, false, false, true)).pass);   // template_match NG
  EVI_CHECK(!engine.evaluate(r, make_pcb(60, 40, false, false, false)).pass); // position_offset NG

  // 4. Review Focus 边界保护：空图、越界 ROI、缺失模板、模板大于 ROI 均不崩溃
  EVI_CHECK(!engine.evaluate(r, cv::Mat()).pass);

  evi::Recipe edge_r = r;
  edge_r.checkpoints = {
      {"oob_roi", "mean_gray", {600, 400, 100, 100}, "", {{"min", 0}, {"max", 255}}},
      {"missing_tpl", "template_match", {0, 0, 200, 200}, "/tmp/nonexistent_tpl.png", {}},
      {"small_roi_tpl", "template_match", {10, 10, 20, 20}, tpl_path, {}},
  };
  const auto res_edge = engine.evaluate(edge_r, ok_img);
  EVI_CHECK(!res_edge.pass);
  EVI_CHECK(res_edge.items.size() == 3);
  for (const auto& it : res_edge.items) EVI_CHECK(!it.pass);

  std::printf("[PASS] test_rules (ok infer=%.2fms)\n", res_ok.infer_ms);
  return 0;
}
