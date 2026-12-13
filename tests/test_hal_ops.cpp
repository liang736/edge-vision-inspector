#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <map>
#include <string>
#include <thread>

#include "common/clock.h"
#include "common/posix_fs.h"
#include "common/sha256.h"
#include "hal/health_watchdog.h"
#include "hal/ota_manager.h"
#include "hal/sysfs_io.h"
#include "test_assert.h"

namespace {

// 简易回环 HTTP 文件服务器，用于确定性测试 OTA 正常升级与篡改拦截。
class MiniHttpServer {
 public:
  MiniHttpServer(std::map<std::string, std::string> routes)
      : routes_(std::move(routes)) {
    lfd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    ::setsockopt(lfd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    struct sockaddr_in addr {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    EVI_CHECK(::bind(lfd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0);
    socklen_t len = sizeof(addr);
    EVI_CHECK(::getsockname(lfd_, reinterpret_cast<struct sockaddr*>(&addr), &len) == 0);
    port_ = ntohs(addr.sin_port);
    EVI_CHECK(::listen(lfd_, 8) == 0);
    th_ = std::thread([this] { serve(); });
  }
  ~MiniHttpServer() {
    stop_.store(true);
    ::shutdown(lfd_, SHUT_RDWR);
    ::close(lfd_);
    if (th_.joinable()) th_.join();
  }
  int port() const { return port_; }

 private:
  void serve() {
    while (!stop_.load()) {
      const int cfd = ::accept(lfd_, nullptr, nullptr);
      if (cfd < 0) break;
      char buf[2048];
      const ssize_t n = ::recv(cfd, buf, sizeof(buf) - 1, 0);
      if (n > 0) {
        buf[n] = '\0';
        std::string req(buf, static_cast<size_t>(n));
        const size_t sp1 = req.find(' ');
        const size_t sp2 = req.find(' ', sp1 + 1);
        const std::string path =
            (sp1 != std::string::npos && sp2 != std::string::npos)
                ? req.substr(sp1 + 1, sp2 - sp1 - 1)
                : "/";
        const auto it = routes_.find(path);
        std::string resp;
        if (it != routes_.end()) {
          resp = "HTTP/1.1 200 OK\r\nContent-Length: " +
                 std::to_string(it->second.size()) + "\r\nConnection: close\r\n\r\n" +
                 it->second;
        } else {
          resp = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        }
        const ssize_t sent = ::send(cfd, resp.data(), resp.size(), MSG_NOSIGNAL);
        (void)sent;
      }
      ::close(cfd);
    }
  }

  std::map<std::string, std::string> routes_;
  int lfd_ = -1;
  int port_ = 0;
  std::atomic<bool> stop_{false};
  std::thread th_;
};

}  // namespace

int main() {
  // 1. SysfsIoController 连续 NG 告警与消音测试（使用临时文件模拟 sysfs）
  const std::string io_dir = "/tmp/evi_test_io";
  evi::fs::mkdir_p(io_dir);
  evi::IoConfig io_cfg;
  io_cfg.led_path = io_dir + "/led";
  io_cfg.buzzer_path = io_dir + "/beep";
  io_cfg.key_device = "";
  io_cfg.ng_alarm_threshold = 3;
  EVI_CHECK(evi::fs::write_file_atomic(io_cfg.led_path, "0"));
  EVI_CHECK(evi::fs::write_file_atomic(io_cfg.buzzer_path, "0"));

  evi::SysfsIoController io(io_cfg);
  io.start();
  io.on_inspection_result(false);
  io.on_inspection_result(false);
  EVI_CHECK(!io.alarm_active());
  io.on_inspection_result(false);
  EVI_CHECK(io.alarm_active());
  std::string v;
  EVI_CHECK(evi::fs::read_file(io_cfg.led_path, v) && v == "1");
  io.silence_alarm();
  EVI_CHECK(!io.alarm_active());
  EVI_CHECK(evi::fs::read_file(io_cfg.buzzer_path, v) && v == "0");
  io.stop();

  // 2. Review Focus: HealthWatchdog 聚合三路心跳，任意一路超时即停止喂狗
  evi::HealthConfig hc;
  hc.data_dir = "/tmp";
  hc.watchdog_path = "";
  hc.heartbeat_timeout_ms = 80;
  evi::HealthWatchdog wdt(hc);
  const int t_ui = wdt.register_thread("ui");
  const int t_cap = wdt.register_thread("capture");
  const int t_db = wdt.register_thread("persist");
  auto s1 = wdt.check_once();
  EVI_CHECK(s1.all_threads_alive && s1.feed_count == 1);
  // 等待 120ms 后仅更新 ui 和 persist，故意让 capture 超时
  std::this_thread::sleep_for(std::chrono::milliseconds(120));
  wdt.beat(t_ui);
  wdt.beat(t_db);
  auto s2 = wdt.check_once();
  EVI_CHECK(!s2.all_threads_alive);
  EVI_CHECK(s2.stalled_thread == "capture");
  EVI_CHECK(s2.feed_count == 1);  // 停止喂狗
  (void)t_cap;

  // 3. Review Focus: OtaManager 正常升级、篡改拦截与连续失败自动回滚
  const std::string ota_dir = "/tmp/evi_test_ota";
  evi::fs::mkdir_p(ota_dir + "/releases/v1.0.0/bin");
  evi::fs::atomic_symlink("releases/v1.0.0", ota_dir + "/current");

  const std::string fake_elf = std::string("\x7f""ELF_FAKE_ARM_BINARY_V110", 24);
  const std::string good_sha = evi::Sha256::hash_hex(fake_elf);
  const std::string bad_sha(64, '0');
  const std::string manifest_ok =
      "{\"version\":\"1.1.0\",\"binary_url\":\"/bin\",\"sha256\":\"" + good_sha + "\"}";

  MiniHttpServer srv({{"/manifest.json", manifest_ok}, {"/bin", fake_elf}});
  evi::OtaConfig oc;
  oc.base_dir = ota_dir;
  oc.server_host = "127.0.0.1";
  oc.server_port = srv.port();
  evi::OtaManager ota(oc);

  // 3a. SHA-256 篡改包必须拒绝
  evi::OtaManifest bad_m{"1.1.0", "/bin", bad_sha};
  std::string err;
  EVI_CHECK(!ota.apply_update(bad_m, err));

  // 3b. 正常拉取 manifest 并原子切换
  evi::OtaManifest m;
  EVI_CHECK(ota.fetch_manifest(m, err) && m.version == "1.1.0");
  EVI_CHECK(ota.apply_update(m, err));
  std::string cur;
  EVI_CHECK(evi::fs::read_symlink(ota_dir + "/current", cur) &&
            cur == "releases/v1.1.0");

  // 3c. 模拟新版本启动 2 次均未 commit -> 自动回滚至 v1.0.0
  std::string info;
  EVI_CHECK(!ota.check_and_rollback_on_boot(info));  // 第 1 次启动
  EVI_CHECK(ota.check_and_rollback_on_boot(info));   // 第 2 次触发回滚
  EVI_CHECK(evi::fs::read_symlink(ota_dir + "/current", cur) &&
            cur == "releases/v1.0.0");

  std::printf("[PASS] test_hal_ops\n");
  return 0;
}
