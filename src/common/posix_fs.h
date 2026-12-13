#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace evi {
namespace fs {

bool exists(const std::string& path);
bool is_directory(const std::string& path);
std::string dirname(const std::string& path);
std::string join(const std::string& a, const std::string& b);

// 递归创建目录（类似 mkdir -p），不调用任何外部命令。
bool mkdir_p(const std::string& path);

bool read_file(const std::string& path, std::string& out);
bool write_file_atomic(const std::string& path, const std::string& data);

// 原子创建或替换软链接：先建临时链接再 POSIX rename 覆盖。
bool atomic_symlink(const std::string& target, const std::string& link_path);
bool read_symlink(const std::string& link_path, std::string& target_out);

// 通过 POSIX statvfs 获取路径所在文件系统已用百分比 [0, 100]，失败返回 -1。
int disk_usage_percent(const std::string& path);

// 列出目录下按字典序排列的普通文件完整路径（可选扩展名过滤）。
std::vector<std::string> list_files(const std::string& dir,
                                    const std::vector<std::string>& exts = {});

}  // namespace fs
}  // namespace evi
