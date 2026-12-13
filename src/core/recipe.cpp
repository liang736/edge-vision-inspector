#include "core/recipe.h"

#include <nlohmann/json.hpp>

#include "common/posix_fs.h"

namespace evi {

bool parse_recipe_json(const std::string& json_str, Recipe& out, std::string& err) {
  try {
    const nlohmann::json j = nlohmann::json::parse(json_str);
    if (!j.is_object()) {
      err = "配方根节点必须为 JSON 对象";
      return false;
    }
    Recipe r;
    r.product_code = j.value("product_code", std::string());
    if (r.product_code.empty()) {
      err = "缺少必填字段 product_code";
      return false;
    }
    r.recipe_version = j.value("recipe_version", std::string("1.0.0"));

    if (j.contains("image_save") && j["image_save"].is_object()) {
      const auto& s = j["image_save"];
      r.image_save.policy = s.value("policy", std::string("ng_only"));
      if (r.image_save.policy != "all" && r.image_save.policy != "ng_only" &&
          r.image_save.policy != "sampled") {
        err = "非法 image_save.policy: " + r.image_save.policy;
        return false;
      }
      r.image_save.sample_interval = s.value("sample_interval", 10);
      if (r.image_save.sample_interval < 1) r.image_save.sample_interval = 1;
      r.image_save.root_dir = s.value("root_dir", std::string("data/captures"));
      r.image_save.jpeg_quality = s.value("jpeg_quality", 85);
      if (r.image_save.jpeg_quality < 10) r.image_save.jpeg_quality = 10;
      if (r.image_save.jpeg_quality > 100) r.image_save.jpeg_quality = 100;
    }

    if (!j.contains("checkpoints") || !j["checkpoints"].is_array() ||
        j["checkpoints"].empty()) {
      err = "checkpoints 必须为非空数组";
      return false;
    }
    for (const auto& item : j["checkpoints"]) {
      if (!item.is_object()) {
        err = "checkpoint 项必须为对象";
        return false;
      }
      CheckpointCfg cp;
      cp.name = item.value("name", std::string());
      cp.type = item.value("type", std::string());
      if (cp.name.empty() || cp.type.empty()) {
        err = "checkpoint 缺少 name 或 type";
        return false;
      }
      if (item.contains("roi")) {
        if (!item["roi"].is_array() || item["roi"].size() != 4) {
          err = "checkpoint '" + cp.name + "' 的 roi 必须为 4 元数组 [x,y,w,h]";
          return false;
        }
        cp.roi.x = item["roi"][0].get<int>();
        cp.roi.y = item["roi"][1].get<int>();
        cp.roi.w = item["roi"][2].get<int>();
        cp.roi.h = item["roi"][3].get<int>();
      }
      cp.template_path = item.value("template_path", std::string());
      if (item.contains("params") && item["params"].is_object()) {
        for (auto it = item["params"].begin(); it != item["params"].end(); ++it) {
          if (it.value().is_number()) {
            cp.params[it.key()] = it.value().get<double>();
          }
        }
      }
      r.checkpoints.push_back(std::move(cp));
    }
    out = std::move(r);
    return true;
  } catch (const std::exception& e) {
    err = std::string("JSON 解析失败: ") + e.what();
    return false;
  }
}

bool load_recipe_file(const std::string& path, Recipe& out, std::string& err) {
  std::string text;
  if (!fs::read_file(path, text)) {
    err = "无法读取配方文件: " + path;
    return false;
  }
  return parse_recipe_json(text, out, err);
}

std::string recipe_to_json(const Recipe& recipe) {
  nlohmann::json j;
  j["product_code"] = recipe.product_code;
  j["recipe_version"] = recipe.recipe_version;
  j["image_save"] = {
      {"policy", recipe.image_save.policy},
      {"sample_interval", recipe.image_save.sample_interval},
      {"root_dir", recipe.image_save.root_dir},
      {"jpeg_quality", recipe.image_save.jpeg_quality},
  };
  nlohmann::json arr = nlohmann::json::array();
  for (const auto& cp : recipe.checkpoints) {
    nlohmann::json c;
    c["name"] = cp.name;
    c["type"] = cp.type;
    c["roi"] = {cp.roi.x, cp.roi.y, cp.roi.w, cp.roi.h};
    if (!cp.template_path.empty()) c["template_path"] = cp.template_path;
    c["params"] = cp.params;
    arr.push_back(std::move(c));
  }
  j["checkpoints"] = std::move(arr);
  return j.dump(2);
}

}  // namespace evi
