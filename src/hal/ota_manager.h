#pragma once

#include <string>

namespace evi {

struct OtaConfig {
  std::string base_dir = "/opt/edge-inspector";
  std::string server_host = "127.0.0.1";
  int server_port = 8888;
  std::string current_version = "1.0.0";
};

struct OtaManifest {
  std::string version;
  std::string binary_path;
  std::string sha256;
};

// 纯 POSIX Socket + C++ SHA-256 + 软链接原子切换 OTA 升级管理器（零 system/popen）。
class OtaManager {
 public:
  explicit OtaManager(OtaConfig cfg);

  // 拉取 /manifest.json 检查是否有新版本。
  bool fetch_manifest(OtaManifest& out, std::string& err) const;

  // 下载二进制 -> 流式 SHA-256 + ELF 魔数校验 -> 写入 releases/<ver>/bin/inspector_ui
  // -> 写 ota_state.json(pending_verify) -> 原子切换 current 软链接。
  bool apply_update(const OtaManifest& manifest, std::string& err);

  // 启动自检：若处于 pending_verify 且 boot_attempts >= 2 则自动回滚 current -> previous。
  // 返回 true 表示触发了回滚。
  bool check_and_rollback_on_boot(std::string& info);

  // 新版本稳定运行后提交状态为 committed。
  bool mark_committed(std::string& err);

  static bool http_get(const std::string& host, int port, const std::string& path,
                       std::string& body_out, std::string& err);

 private:
  std::string state_file() const;
  OtaConfig cfg_;
};

}  // namespace evi
