#include "core/rule_registry.h"

namespace evi {

RuleRegistry& RuleRegistry::instance() {
  static RuleRegistry g;
  return g;
}

void RuleRegistry::register_rule(const std::string& type, RuleFn fn) {
  std::lock_guard<std::mutex> lock(mu_);
  rules_[type] = std::move(fn);
}

bool RuleRegistry::has_rule(const std::string& type) const {
  std::lock_guard<std::mutex> lock(mu_);
  return rules_.find(type) != rules_.end();
}

RuleResult RuleRegistry::execute(const cv::Mat& bgr, const CheckpointCfg& cfg) const {
  RuleFn fn;
  {
    std::lock_guard<std::mutex> lock(mu_);
    const auto it = rules_.find(cfg.type);
    if (it != rules_.end()) fn = it->second;
  }
  if (!fn) {
    RuleResult res;
    res.name = cfg.name;
    res.type = cfg.type;
    res.pass = false;
    res.detail = "未知规则类型: " + cfg.type;
    return res;
  }
  return fn(bgr, cfg);
}

std::vector<std::string> RuleRegistry::list_types() const {
  std::lock_guard<std::mutex> lock(mu_);
  std::vector<std::string> out;
  out.reserve(rules_.size());
  for (const auto& kv : rules_) out.push_back(kv.first);
  return out;
}

}  // namespace evi
