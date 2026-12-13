#include "net/http_ops_server.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <sstream>

namespace evi {
namespace {

std::string to_lower_copy(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string trim(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
  size_t b = s.size();
  while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
  return s.substr(a, b - a);
}

const char* status_text(int code) {
  switch (code) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 404: return "Not Found";
    default: return "Internal Server Error";
  }
}

}  // namespace

HttpOpsServer::HttpOpsServer(std::string bind_addr, int port, std::string token,
                             Handler handler)
    : bind_addr_(std::move(bind_addr)),
      requested_port_(port),
      token_(std::move(token)),
      handler_(std::move(handler)) {}

HttpOpsServer::~HttpOpsServer() { stop(); }

bool HttpOpsServer::start(std::string& err) {
  listen_fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (listen_fd_ < 0) {
    err = std::string("socket failed: ") + std::strerror(errno);
    return false;
  }
  int opt = 1;
  ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

  struct sockaddr_in addr {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(static_cast<uint16_t>(requested_port_));
  if (bind_addr_.empty() || bind_addr_ == "0.0.0.0") {
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
  } else if (::inet_pton(AF_INET, bind_addr_.c_str(), &addr.sin_addr) != 1) {
    err = "无效监听地址: " + bind_addr_;
    ::close(listen_fd_);
    listen_fd_ = -1;
    return false;
  }
  if (::bind(listen_fd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0) {
    err = std::string("bind failed: ") + std::strerror(errno);
    ::close(listen_fd_);
    listen_fd_ = -1;
    return false;
  }
  socklen_t len = sizeof(addr);
  if (::getsockname(listen_fd_, reinterpret_cast<struct sockaddr*>(&addr), &len) == 0) {
    bound_port_ = ntohs(addr.sin_port);
  }
  if (::listen(listen_fd_, 16) != 0) {
    err = std::string("listen failed: ") + std::strerror(errno);
    ::close(listen_fd_);
    listen_fd_ = -1;
    return false;
  }

  stop_.store(false);
  thread_ = std::thread([this] { accept_loop(); });
  return true;
}

void HttpOpsServer::stop() {
  stop_.store(true);
  if (listen_fd_ >= 0) {
    ::shutdown(listen_fd_, SHUT_RDWR);
    ::close(listen_fd_);
    listen_fd_ = -1;
  }
  if (thread_.joinable()) thread_.join();
}

void HttpOpsServer::accept_loop() {
  struct pollfd pfd {};
  pfd.fd = listen_fd_;
  pfd.events = POLLIN;
  while (!stop_.load()) {
    const int rc = ::poll(&pfd, 1, 200);
    if (rc <= 0) continue;
    const int cfd = ::accept(listen_fd_, nullptr, nullptr);
    if (cfd < 0) continue;
    handle_client(cfd);
    ::close(cfd);
  }
}

void HttpOpsServer::handle_client(int cfd) {
  struct timeval tv {3, 0};
  ::setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
  ::setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

  std::string raw;
  char buf[4096];
  size_t header_end = std::string::npos;
  size_t content_len = 0;

  while (raw.size() < 2 * 1024 * 1024) {
    const ssize_t n = ::recv(cfd, buf, sizeof(buf), 0);
    if (n <= 0) break;
    raw.append(buf, static_cast<size_t>(n));
    if (header_end == std::string::npos) {
      header_end = raw.find("\r\n\r\n");
      if (header_end != std::string::npos) {
        std::istringstream iss(raw.substr(0, header_end));
        std::string line;
        while (std::getline(iss, line)) {
          const size_t col = line.find(':');
          if (col != std::string::npos &&
              to_lower_copy(trim(line.substr(0, col))) == "content-length") {
            content_len = static_cast<size_t>(std::atoi(trim(line.substr(col + 1)).c_str()));
          }
        }
      }
    }
    if (header_end != std::string::npos && raw.size() >= header_end + 4 + content_len) {
      break;
    }
  }
  if (header_end == std::string::npos) return;

  HttpRequest req;
  std::istringstream iss(raw.substr(0, header_end));
  std::string req_line;
  if (!std::getline(iss, req_line)) return;
  {
    std::istringstream rls(req_line);
    rls >> req.method >> req.path;
    const size_t q = req.path.find('?');
    if (q != std::string::npos) req.path = req.path.substr(0, q);
  }
  std::string line;
  while (std::getline(iss, line)) {
    const size_t col = line.find(':');
    if (col != std::string::npos) {
      req.headers[to_lower_copy(trim(line.substr(0, col)))] = trim(line.substr(col + 1));
    }
  }
  if (content_len > 0 && raw.size() >= header_end + 4) {
    req.body = raw.substr(header_end + 4, content_len);
  }

  HttpResponse resp;
  if (!token_.empty()) {
    const auto it = req.headers.find("authorization");
    const std::string expected = "Bearer " + token_;
    if (it == req.headers.end() || it->second != expected) {
      resp.status = 401;
      resp.body = "{\"ok\":false,\"error\":\"unauthorized\"}";
    }
  }
  if (resp.status == 200 && handler_) {
    resp = handler_(req);
  }

  std::ostringstream oss;
  oss << "HTTP/1.1 " << resp.status << " " << status_text(resp.status) << "\r\n"
      << "Content-Type: " << resp.content_type << "\r\n"
      << "Content-Length: " << resp.body.size() << "\r\n"
      << "Connection: close\r\n\r\n"
      << resp.body;
  const std::string wire = oss.str();
  size_t sent = 0;
  while (sent < wire.size()) {
    const ssize_t n = ::send(cfd, wire.data() + sent, wire.size() - sent, MSG_NOSIGNAL);
    if (n <= 0) break;
    sent += static_cast<size_t>(n);
  }
}

}  // namespace evi
