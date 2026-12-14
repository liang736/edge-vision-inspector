#include "common/posix_fs.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace evi {
namespace fs {

bool exists(const std::string& path) {
  struct stat st {};
  return ::lstat(path.c_str(), &st) == 0;
}

bool is_directory(const std::string& path) {
  struct stat st {};
  return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string dirname(const std::string& path) {
  if (path.empty()) return ".";
  size_t end = path.size();
  while (end > 1 && path[end - 1] == '/') --end;
  const size_t pos = path.find_last_of('/', end - 1);
  if (pos == std::string::npos) return ".";
  if (pos == 0) return "/";
  return path.substr(0, pos);
}

std::string join(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  if (a.back() == '/') return a + b;
  return a + "/" + b;
}

bool mkdir_p(const std::string& path) {
  if (path.empty() || path == "." || path == "/") return true;
  if (is_directory(path)) return true;

  std::string current;
  size_t start = 0;
  if (path[0] == '/') {
    current = "/";
    start = 1;
  }
  while (start <= path.size()) {
    const size_t slash = path.find('/', start);
    const std::string part = (slash == std::string::npos)
                                 ? path.substr(start)
                                 : path.substr(start, slash - start);
    if (!part.empty()) {
      if (!current.empty() && current.back() != '/') current.push_back('/');
      current += part;
      if (::mkdir(current.c_str(), 0755) != 0 && errno != EEXIST) {
        return false;
      }
    }
    if (slash == std::string::npos) break;
    start = slash + 1;
  }
  return is_directory(path);
}

bool read_file(const std::string& path, std::string& out) {
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs.is_open()) return false;
  std::ostringstream oss;
  oss << ifs.rdbuf();
  out = oss.str();
  return true;
}

namespace {
std::atomic<uint64_t> g_tmp_seq{0};

void fsync_dir(const std::string& dir_path) {
  const int dfd = ::open(dir_path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (dfd >= 0) {
    ::fsync(dfd);
    ::close(dfd);
  }
}
}  // namespace

bool write_file_atomic(const std::string& path, const std::string& data) {
  const std::string parent = dirname(path);
  if (!mkdir_p(parent)) return false;
  const uint64_t seq = g_tmp_seq.fetch_add(1, std::memory_order_relaxed);
  const std::string tmp =
      path + ".tmp." + std::to_string(::getpid()) + "." + std::to_string(seq);
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (fd < 0) return false;
  size_t offset = 0;
  while (offset < data.size()) {
    const ssize_t n = ::write(fd, data.data() + offset, data.size() - offset);
    if (n < 0) {
      if (errno == EINTR) continue;
      ::close(fd);
      ::unlink(tmp.c_str());
      return false;
    }
    offset += static_cast<size_t>(n);
  }
  ::fsync(fd);
  ::close(fd);
  if (::rename(tmp.c_str(), path.c_str()) != 0) {
    ::unlink(tmp.c_str());
    return false;
  }
  fsync_dir(parent);
  return true;
}

bool atomic_symlink(const std::string& target, const std::string& link_path) {
  const std::string parent = dirname(link_path);
  if (!mkdir_p(parent)) return false;
  const uint64_t seq = g_tmp_seq.fetch_add(1, std::memory_order_relaxed);
  const std::string tmp =
      link_path + ".lnk." + std::to_string(::getpid()) + "." + std::to_string(seq);
  ::unlink(tmp.c_str());
  if (::symlink(target.c_str(), tmp.c_str()) != 0) return false;
  if (::rename(tmp.c_str(), link_path.c_str()) != 0) {
    ::unlink(tmp.c_str());
    return false;
  }
  fsync_dir(parent);
  return true;
}

bool read_symlink(const std::string& link_path, std::string& target_out) {
  char buf[4096];
  const ssize_t n = ::readlink(link_path.c_str(), buf, sizeof(buf) - 1);
  if (n < 0) return false;
  buf[n] = '\0';
  target_out.assign(buf, static_cast<size_t>(n));
  return true;
}

int disk_usage_percent(const std::string& path) {
  struct statvfs st {};
  if (::statvfs(path.c_str(), &st) != 0 || st.f_blocks == 0) return -1;
  const double total = static_cast<double>(st.f_blocks);
  const double avail = static_cast<double>(st.f_bavail);
  const double used_pct = ((total - avail) / total) * 100.0;
  int pct = static_cast<int>(used_pct + 0.5);
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  return pct;
}

namespace {
std::string to_lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
}  // namespace

std::vector<std::string> list_files(const std::string& dir,
                                    const std::vector<std::string>& exts) {
  std::vector<std::string> out;
  DIR* d = ::opendir(dir.c_str());
  if (d == nullptr) return out;
  std::vector<std::string> lower_exts;
  for (const auto& e : exts) lower_exts.push_back(to_lower(e));

  while (struct dirent* ent = ::readdir(d)) {
    const std::string name = ent->d_name;
    if (name == "." || name == "..") continue;
    const std::string full = join(dir, name);
    struct stat st {};
    if (::stat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
    if (!lower_exts.empty()) {
      const std::string lower = to_lower(name);
      bool matched = false;
      for (const auto& ext : lower_exts) {
        if (lower.size() >= ext.size() &&
            lower.compare(lower.size() - ext.size(), ext.size(), ext) == 0) {
          matched = true;
          break;
        }
      }
      if (!matched) continue;
    }
    out.push_back(full);
  }
  ::closedir(d);
  std::sort(out.begin(), out.end());
  return out;
}

}  // namespace fs
}  // namespace evi
