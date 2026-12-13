#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace evi {

// 纯 C++ FIPS 180-4 SHA-256 实现，零 OpenSSL 外部依赖。
class Sha256 {
 public:
  Sha256();
  void reset();
  void update(const void* data, size_t len);
  std::string final_hex();

  static std::string hash_hex(const std::string& data);
  static bool hash_file(const std::string& path, std::string& hex_out);

 private:
  void transform(const uint8_t block[64]);

  uint32_t state_[8];
  uint64_t bitlen_;
  uint8_t buffer_[64];
  size_t datalen_;
};

}  // namespace evi
