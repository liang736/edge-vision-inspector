#pragma once

#include <opencv2/core.hpp>

#include "core/rule_registry.h"

namespace evi {

RuleResult eval_mean_gray(const cv::Mat& bgr, const CheckpointCfg& cfg);
RuleResult eval_template_match(const cv::Mat& bgr, const CheckpointCfg& cfg);
RuleResult eval_color_area(const cv::Mat& bgr, const CheckpointCfg& cfg);
RuleResult eval_edge_contour(const cv::Mat& bgr, const CheckpointCfg& cfg);
RuleResult eval_position_offset(const cv::Mat& bgr, const CheckpointCfg& cfg);

}  // namespace evi
