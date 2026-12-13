#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <string>
#include <thread>

namespace evi {

struct HttpRequest {
  std::string method;
  std::string path;
  std::map<std::string, std::string> headers;
  std::string body;
};

struct HttpResponse {
  int status = 200;
  std::string content_type = "application/json; charset=utf-8";
  std::string body;
};

// 轻量原生 POSIX Socket HTTP 运维服务（零第三方库依赖，支持可选 Bearer Token）。
class HttpOpsServer {
 public:
  using Handler = std::function<HttpResponse(const HttpRequest&)>;

  HttpOpsServer(std::string bind_addr, int port, std::string token, Handler handler);
  ~HttpOpsServer();
  HttpOpsServer(const HttpOpsServer&) = delete;
  HttpOpsServer& operator=(const HttpOpsServer&) = delete;

  bool start(std::string& err);
  void stop();
  int port() const { return bound_port_; }

 private:
  void accept_loop();
  void handle_client(int cfd);

  std::string bind_addr_;
  int requested_port_ = 8080;
  int bound_port_ = 0;
  std::string token_;
  Handler handler_;

  int listen_fd_ = -1;
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

}  // namespace evi
