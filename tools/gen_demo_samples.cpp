// 生成确定性的模拟工业 PCB 合格/缺陷样本与标准模板图（供 CTest、WSL 演示与离线回放）。
#include <cstdio>
#include <string>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include "common/posix_fs.h"

namespace {

cv::Mat make_base_pcb(int dx, int dy, bool dark_defect, bool color_defect,
                      bool missing_logo) {
  cv::Mat img(480, 640, CV_8UC3, cv::Scalar(40, 120, 45));  // 绿色阻焊底板
  if (color_defect) {
    // 阻焊大面积发灰/露铜缺陷
    cv::rectangle(img, cv::Rect(40, 40, 560, 400), cv::Scalar(110, 110, 115), -1);
  }
  if (dark_defect) {
    img *= 0.25;
  }
  // 白色丝印外框
  cv::rectangle(img, cv::Rect(60, 50, 520, 380), cv::Scalar(235, 235, 235), 3);

  // 中心高亮目标块（用于 position_offset 质心检测）
  const int cx = 320 + dx;
  const int cy = 240 + dy;
  cv::rectangle(img, cv::Rect(cx - 45, cy - 30, 90, 60), cv::Scalar(240, 240, 240), -1);
  cv::circle(img, cv::Point(cx, cy), 12, cv::Scalar(35, 35, 35), -1);

  // 左上角丝印定位标识（用于 template_match 模板匹配）
  if (!missing_logo) {
    cv::rectangle(img, cv::Rect(110, 90, 80, 50), cv::Scalar(245, 245, 245), -1);
    cv::rectangle(img, cv::Rect(122, 102, 56, 26), cv::Scalar(30, 30, 30), 3);
    cv::line(img, cv::Point(122, 102), cv::Point(178, 128), cv::Scalar(30, 30, 30), 2);
  }
  return img;
}

}  // namespace

int main(int argc, char** argv) {
  const std::string sample_dir = argc > 1 ? argv[1] : "data/samples";
  const std::string tpl_dir = argc > 2 ? argv[2] : "config/templates";

  evi::fs::mkdir_p(sample_dir + "/ok");
  evi::fs::mkdir_p(sample_dir + "/ng");
  evi::fs::mkdir_p(tpl_dir);

  // 提取标准模板图
  const cv::Mat std_pcb = make_base_pcb(0, 0, false, false, false);
  cv::Mat tpl = std_pcb(cv::Rect(110, 90, 80, 50)).clone();
  cv::imwrite(tpl_dir + "/logo.png", tpl);

  for (int i = 1; i <= 5; ++i) {
    char name[32];
    std::snprintf(name, sizeof(name), "/ok/%03d.jpg", i);
    cv::Mat ok_img = make_base_pcb((i - 3) * 3, (i - 3) * 2, false, false, false);
    cv::imwrite(sample_dir + name, ok_img);
  }

  // 5 种典型 NG 缺陷：暗光、色差、缺印、偏移、复合
  cv::imwrite(sample_dir + "/ng/001.jpg", make_base_pcb(0, 0, true, false, false));
  cv::imwrite(sample_dir + "/ng/002.jpg", make_base_pcb(0, 0, false, true, false));
  cv::imwrite(sample_dir + "/ng/003.jpg", make_base_pcb(0, 0, false, false, true));
  cv::imwrite(sample_dir + "/ng/004.jpg", make_base_pcb(75, 45, false, false, false));
  cv::imwrite(sample_dir + "/ng/005.jpg", make_base_pcb(-70, -40, false, true, true));

  std::printf("Generated 5 OK + 5 NG samples in %s and template in %s\n",
              sample_dir.c_str(), tpl_dir.c_str());
  return 0;
}
