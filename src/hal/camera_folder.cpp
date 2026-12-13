#include "hal/camera_folder.h"

#include <opencv2/imgcodecs.hpp>

#include "common/posix_fs.h"

namespace evi {

FolderImageSource::FolderImageSource(std::vector<std::string> dirs)
    : dirs_(std::move(dirs)) {}

bool FolderImageSource::open() {
  files_.clear();
  idx_ = 0;
  const std::vector<std::string> exts = {".jpg", ".jpeg", ".png", ".bmp"};
  for (const auto& d : dirs_) {
    auto list = fs::list_files(d, exts);
    files_.insert(files_.end(), list.begin(), list.end());
  }
  open_ = !files_.empty();
  return open_;
}

bool FolderImageSource::grab(cv::Mat& out_bgr) {
  if (!open_ || files_.empty()) return false;
  const std::string& p = files_[idx_ % files_.size()];
  ++idx_;
  out_bgr = cv::imread(p, cv::IMREAD_COLOR);
  return !out_bgr.empty();
}

void FolderImageSource::close() { open_ = false; }

}  // namespace evi
