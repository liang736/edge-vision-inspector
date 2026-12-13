#pragma once

#include <string>

#include <opencv2/core.hpp>

namespace evi {

class ICameraSource {
 public:
  virtual ~ICameraSource() = default;
  virtual bool open() = 0;
  virtual bool grab(cv::Mat& out_bgr) = 0;
  virtual void close() = 0;
  virtual bool is_open() const = 0;
  virtual std::string name() const = 0;
};

}  // namespace evi
