#pragma once

#include <map>
#include <string>
#include <vector>

namespace evi {

struct RoiRect {
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;
};

struct CheckpointCfg {
  std::string name;
  std::string type;          // mean_gray | template_match | color_area | edge_contour | position_offset
  RoiRect roi;               // 若 w==0 && h==0 则默认整图
  std::string template_path; // 仅 template_match 使用
  std::map<std::string, double> params;
};

struct ImageSaveCfg {
  std::string policy = "ng_only";  // all | ng_only | sampled
  int sample_interval = 10;
  std::string root_dir = "data/captures";
  int jpeg_quality = 85;
};

struct Recipe {
  std::string product_code;
  std::string recipe_version = "1.0.0";
  ImageSaveCfg image_save;
  std::vector<CheckpointCfg> checkpoints;
};

bool parse_recipe_json(const std::string& json_str, Recipe& out, std::string& err);
bool load_recipe_file(const std::string& path, Recipe& out, std::string& err);
std::string recipe_to_json(const Recipe& recipe);

}  // namespace evi
