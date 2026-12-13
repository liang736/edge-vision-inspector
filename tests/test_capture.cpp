#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include <opencv2/imgcodecs.hpp>

#include "common/clock.h"
#include "common/posix_fs.h"
#include "hal/camera_folder.h"
#include "hal/camera_v4l2.h"
#include "hal/frame_ring.h"
#include "test_assert.h"

int main() {
  // 1. FrameSlot 并发写入与只读快照验证
  evi::FrameSlot slot;
  std::thread producer([&] {
    for (int i = 0; i < 30; ++i) {
      cv::Mat m(60, 80, CV_8UC3, cv::Scalar(i, i, i));
      slot.publish(std::move(m), evi::now_us());
    }
  });
  producer.join();
  auto pkt = slot.latest();
  EVI_CHECK(pkt != nullptr);
  EVI_CHECK(pkt->seq == 30);
  EVI_CHECK(pkt->bgr.cols == 80 && pkt->bgr.rows == 60);

  // 2. FolderImageSource 循环读取
  const std::string dir = "/tmp/evi_test_capture";
  evi::fs::mkdir_p(dir);
  cv::imwrite(dir + "/01.jpg", cv::Mat(120, 160, CV_8UC3, cv::Scalar(10, 80, 20)));
  cv::imwrite(dir + "/02.jpg", cv::Mat(120, 160, CV_8UC3, cv::Scalar(80, 10, 20)));
  evi::FolderImageSource src({dir});
  EVI_CHECK(src.open() && src.file_count() == 2);
  cv::Mat f;
  for (int i = 0; i < 4; ++i) {
    EVI_CHECK(src.grab(f) && f.cols == 160 && f.rows == 120);
  }
  src.close();

  // 3. V4L2 JPEG 头尾完整性校验 + 无设备优雅失败
  const uint8_t good_jpg[] = {0xFF, 0xD8, 0x11, 0x22, 0xFF, 0xD9};
  const uint8_t bad_jpg[] = {0xFF, 0xD8, 0x11, 0x22, 0x33, 0x44};
  EVI_CHECK(evi::V4l2CameraSource::has_valid_jpeg_markers(good_jpg, sizeof(good_jpg)));
  EVI_CHECK(!evi::V4l2CameraSource::has_valid_jpeg_markers(bad_jpg, sizeof(bad_jpg)));
  evi::V4l2CameraSource bogus("/dev/video_nonexistent_99");
  EVI_CHECK(!bogus.open());

  std::printf("[PASS] test_capture\n");
  return 0;
}
