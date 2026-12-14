#include "hal/ota_manager.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <nlohmann/json.hpp>

#include "common/logger.h"
#include "common/posix_fs.h"
#include "common/sha256.h"

namespace evi {

OtaManager::OtaManager(OtaConfig cfg) : cfg_(std::move(cfg)) {}

std::string OtaManager::state_file() const {
  return fs::join(cfg_.base_dir, "ota_state.json");
}

bool OtaManager::http_get(const std::string& host, int port,
                          const std::string& path, std::string& body_out,
                          std::string& err) {
  struct addrinfo hints {};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  struct addrinfo* res = nullptr;
  const std::string port_str = std::to_string(port);
  if (::getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 ||
      res == nullptr) {
    err = "无法解析 OTA 主机: " + host;
    return false;
  }
  const int fd = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
  if (fd < 0) {
    ::freeaddrinfo(res);
    err = "socket 创建失败";
    return false;
  }
  struct timeval tv {5, 0};
  ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  if (::connect(fd, res->ai_addr, res->ai_addrlen) != 0) {
    ::close(fd);
    ::freeaddrinfo(res);
    err = "连接 OTA 服务器失败";
    return false;
  }
  ::freeaddrinfo(res);

  const std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + host +
                          "\r\nConnection: close\r\n\r\n";
  size_t sent = 0;
  while (sent < req.size()) {
    const ssize_t n = ::send(fd, req.data() + sent, req.size() - sent, MSG_NOSIGNAL);
    if (n <= 0) {
      ::close(fd);
      err = "发送 HTTP 请求失败";
      return false;
    }
    sent += static_cast<size_t>(n);
  }

  constexpr size_t kMaxOtaBytes = 64U * 1024U * 1024U;
  std::string raw;
  char buf[4096];
  for (;;) {
    const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
    if (n > 0) {
      if (raw.size() + static_cast<size_t>(n) > kMaxOtaBytes) {
        ::close(fd);
        err = "OTA 响应体积超过 64MB 上限";
        return false;
      }
      raw.append(buf, static_cast<size_t>(n));
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    break;
  }
  ::close(fd);

  const size_t sep = raw.find("\r\n\r\n");
  if (sep == std::string::npos) {
    err = "HTTP 响应格式无效";
    return false;
  }
  const std::string header = raw.substr(0, sep);
  if (header.find(" 200 ") == std::string::npos) {
    err = "HTTP 非 200 响应";
    return false;
  }
  body_out = raw.substr(sep + 4);
  return true;
}

bool OtaManager::fetch_manifest(OtaManifest& out, std::string& err) const {
  std::string body;
  if (!http_get(cfg_.server_host, cfg_.server_port, "/manifest.json", body, err)) {
    return false;
  }
  try {
    const auto j = nlohmann::json::parse(body);
    out.version = j.at("version").get<std::string>();
    out.binary_path = j.at("binary_url").get<std::string>();
    out.sha256 = j.at("sha256").get<std::string>();
    return !out.version.empty() && !out.binary_path.empty() && out.sha256.size() == 64;
  } catch (const std::exception& e) {
    err = std::string("manifest.json 解析失败: ") + e.what();
    return false;
  }
}

bool OtaManager::apply_update(const OtaManifest& manifest, std::string& err) {
  std::string bin_data;
  if (!http_get(cfg_.server_host, cfg_.server_port, manifest.binary_path,
                bin_data, err)) {
    return false;
  }
  // 校验 ELF 魔数
  if (bin_data.size() < 4 || bin_data[0] != '\x7f' || bin_data[1] != 'E' ||
      bin_data[2] != 'L' || bin_data[3] != 'F') {
    err = "升级包不是有效的 ELF 可执行文件";
    return false;
  }
  // 校验纯 C++ SHA-256
  const std::string digest = Sha256::hash_hex(bin_data);
  if (digest != manifest.sha256) {
    err = "SHA-256 校验失败: got=" + digest + " expected=" + manifest.sha256;
    return false;
  }

  const std::string rel_dir = "releases/v" + manifest.version;
  const std::string abs_bin =
      fs::join(fs::join(cfg_.base_dir, rel_dir), "bin/inspector_ui");
  if (!fs::write_file_atomic(abs_bin, bin_data)) {
    err = "写入新版本二进制失败: " + abs_bin;
    return false;
  }
  ::chmod(abs_bin.c_str(), 0755);

  // 保存旧 current 指向到 previous 软链
  const std::string cur_link = fs::join(cfg_.base_dir, "current");
  const std::string prev_link = fs::join(cfg_.base_dir, "previous");
  std::string prev_target;
  if (fs::read_symlink(cur_link, prev_target)) {
    fs::atomic_symlink(prev_target, prev_link);
  }

  nlohmann::json st;
  st["status"] = "pending_verify";
  st["active"] = rel_dir;
  st["previous"] = prev_target;
  st["boot_attempts"] = 0;
  if (!fs::write_file_atomic(state_file(), st.dump(2))) {
    err = "写入 ota_state.json 失败";
    return false;
  }
  if (!fs::atomic_symlink(rel_dir, cur_link)) {
    err = "原子切换 current 软链接失败";
    return false;
  }
  EVI_LOG_INFO("ota", "升级包 v%s 校验通过并已切换 current -> %s",
               manifest.version.c_str(), rel_dir.c_str());
  return true;
}

bool OtaManager::check_and_rollback_on_boot(std::string& info) {
  std::string text;
  if (!fs::read_file(state_file(), text)) return false;
  try {
    auto st = nlohmann::json::parse(text);
    if (st.value("status", std::string()) != "pending_verify") return false;
    const int attempts = st.value("boot_attempts", 0) + 1;
    st["boot_attempts"] = attempts;
    if (attempts >= 2) {
      const std::string prev = st.value("previous", std::string());
      if (!prev.empty()) {
        fs::atomic_symlink(prev, fs::join(cfg_.base_dir, "current"));
      }
      st["status"] = "rolled_back";
      fs::write_file_atomic(state_file(), st.dump(2));
      info = "检测到新版本连续启动失败，已回滚至 " + prev;
      EVI_LOG_WARN("ota", "%s", info.c_str());
      return true;
    }
    fs::write_file_atomic(state_file(), st.dump(2));
    return false;
  } catch (...) {
    return false;
  }
}

bool OtaManager::mark_committed(std::string& err) {
  std::string text;
  if (!fs::read_file(state_file(), text)) return true;
  try {
    auto st = nlohmann::json::parse(text);
    st["status"] = "committed";
    if (!fs::write_file_atomic(state_file(), st.dump(2))) {
      err = "更新 ota_state.json 失败";
      return false;
    }
    return true;
  } catch (const std::exception& e) {
    err = e.what();
    return false;
  }
}

}  // namespace evi
