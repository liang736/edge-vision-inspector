#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <string>

#include "net/http_ops_server.h"
#include "test_assert.h"

namespace {
std::string raw_http(int port, const std::string& req) {
  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  struct sockaddr_in addr {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(port));
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  EVI_CHECK(::connect(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) == 0);
  EVI_CHECK(::send(fd, req.data(), req.size(), 0) == static_cast<ssize_t>(req.size()));
  std::string out;
  char buf[2048];
  for (;;) {
    const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
    if (n <= 0) break;
    out.append(buf, static_cast<size_t>(n));
  }
  ::close(fd);
  return out;
}
}  // namespace

int main() {
  evi::HttpOpsServer srv(
      "127.0.0.1", 0, "secret-tok", [](const evi::HttpRequest& req) {
        evi::HttpResponse r;
        if (req.method == "GET" && req.path == "/api/status") {
          r.body = "{\"ok\":true,\"yield\":99.5}";
        } else if (req.method == "POST" && req.path == "/api/recipe") {
          if (req.body.find("product_code") != std::string::npos) {
            r.body = "{\"ok\":true}";
          } else {
            r.status = 400;
            r.body = "{\"ok\":false}";
          }
        } else {
          r.status = 404;
          r.body = "{\"ok\":false}";
        }
        return r;
      });
  std::string err;
  EVI_CHECK(srv.start(err) && srv.port() > 0);

  // 1. 无 Token 返回 401
  const std::string r401 =
      raw_http(srv.port(), "GET /api/status HTTP/1.1\r\nHost: localhost\r\n\r\n");
  EVI_CHECK(r401.find("401 Unauthorized") != std::string::npos);

  // 2. 带正确 Token 返回 200 JSON
  const std::string r200 =
      raw_http(srv.port(),
               "GET /api/status HTTP/1.1\r\nHost: localhost\r\n"
               "Authorization: Bearer secret-tok\r\n\r\n");
  EVI_CHECK(r200.find("200 OK") != std::string::npos);
  EVI_CHECK(r200.find("99.5") != std::string::npos);

  // 3. POST 非法配方返回 400，合法返回 200
  const std::string bad_body = "{}";
  const std::string r400 =
      raw_http(srv.port(),
               "POST /api/recipe HTTP/1.1\r\nHost: localhost\r\n"
               "Authorization: Bearer secret-tok\r\nContent-Length: " +
                   std::to_string(bad_body.size()) + "\r\n\r\n" + bad_body);
  EVI_CHECK(r400.find("400 Bad Request") != std::string::npos);

  const std::string ok_body = "{\"product_code\":\"PCB-1\"}";
  const std::string rpost =
      raw_http(srv.port(),
               "POST /api/recipe HTTP/1.1\r\nHost: localhost\r\n"
               "Authorization: Bearer secret-tok\r\nContent-Length: " +
                   std::to_string(ok_body.size()) + "\r\n\r\n" + ok_body);
  EVI_CHECK(rpost.find("200 OK") != std::string::npos);

  // 4. 回归测试：非法负值 Content-Length 返回 400；超大 Content-Length 返回 413
  const std::string rneg =
      raw_http(srv.port(),
               "POST /api/recipe HTTP/1.1\r\nHost: localhost\r\n"
               "Authorization: Bearer secret-tok\r\nContent-Length: -5\r\n\r\n");
  EVI_CHECK(rneg.find("400 Bad Request") != std::string::npos);

  const std::string rbig =
      raw_http(srv.port(),
               "POST /api/recipe HTTP/1.1\r\nHost: localhost\r\n"
               "Authorization: Bearer secret-tok\r\nContent-Length: 9999999\r\n\r\n");
  EVI_CHECK(rbig.find("413 Payload Too Large") != std::string::npos);

  srv.stop();
  std::printf("[PASS] test_http_ops\n");
  return 0;
}
