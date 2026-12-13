#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "hal/camera_source.h"

namespace evi {

// 本地样本目录循环回放采集源（支持 WSL/CI 与无摄像头离线演示）。
class FolderImageSource : public ICameraSource {
 public:
  explicit FolderImageSource(std::vector<std::string> dirs);

  bool open() override;
  bool grab(cv::Mat& out_bgr) override;
  void close() override;
  bool is_open() const override { return open_; }
  std::string name() const override { return "folder"; }

  size_t file_count() const { return files_.size(); }

 private:
  std::vector<std::string> dirs_;
  std::vector<std::string> files_;
  size_t idx_ = 0;
  bool open_ = false;
};

}  // namespace evi
