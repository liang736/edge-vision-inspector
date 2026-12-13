#include <cstdio>
#include <string>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "common/posix_fs.h"
#include "core/inspection_engine.h"
#include "hal/fbdev_display.h"
#include "ui/lvgl_app.h"
#include "test_assert.h"

int main() {
  lv_init();
  evi::FbdevDisplay disp("/dev/fb0", 1024, 600, true);
  EVI_CHECK(disp.init() && disp.is_headless());

  evi::Recipe r;
  r.product_code = "PCB-UI";
  r.recipe_version = "1.0.0";
  r.checkpoints = {{"gray", "mean_gray", {20, 20, 200, 200}, "", {{"min", 50}, {"max", 220}}}};

  evi::LvglApp app(1024, 600);
  app.build("1.0.0", r, {});

  cv::Mat sample(480, 640, CV_8UC3, cv::Scalar(40, 120, 45));
  cv::rectangle(sample, cv::Rect(60, 60, 520, 360), cv::Scalar(230, 230, 230), 3);

  evi::InspectionEngine engine;
  const auto res = engine.evaluate(r, sample);
  EVI_CHECK(res.pass);

  evi::YieldSummary y{10, 9, 1, 90.0};
  evi::LatencySnapshot lat{10, 14.2, 13.8, 18.5, 20.1, 14.0};
  evi::HealthStatus hs{24, true, false, true, "", 5};

  app.push_inspection_result(res, y, lat, 0);
  app.push_health(hs, "Samples");

  for (int i = 0; i < 6; ++i) {
    lv_tick_inc(20);
    app.process_updates();
    lv_timer_handler();
  }
  EVI_CHECK(app.rendered_results() == 1);

  const std::string png = "/tmp/evi_test_ui_headless.png";
  EVI_CHECK(disp.save_png(png));
  cv::Mat shot = cv::imread(png, cv::IMREAD_COLOR);
  EVI_CHECK(!shot.empty() && shot.cols == 1024 && shot.rows == 600);
  // 校验非全黑画布
  EVI_CHECK(cv::mean(shot)[0] + cv::mean(shot)[1] + cv::mean(shot)[2] > 20.0);

  // 校验页签切换不崩溃
  app.select_tab(1);
  lv_tick_inc(20);
  lv_timer_handler();
  app.select_tab(2);
  lv_tick_inc(20);
  lv_timer_handler();
  app.select_tab(3);
  lv_tick_inc(20);
  lv_timer_handler();

  std::printf("[PASS] test_ui_headless\n");
  return 0;
}
