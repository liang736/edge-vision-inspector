#include "common/sha256.h"

#include <cstdio>
#include <cstring>
#include <fstream>

namespace evi {
namespace {

constexpr uint32_t kK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

inline uint32_t rotr(uint32_t x, uint32_t n) { return (x >> n) | (x << (32U - n)); }

}  // namespace

Sha256::Sha256() { reset(); }

void Sha256::reset() {
  state_[0] = 0x6a09e667;
  state_[1] = 0xbb67ae85;
  state_[2] = 0x3c6ef372;
  state_[3] = 0xa54ff53a;
  state_[4] = 0x510e527f;
  state_[5] = 0x9b05688c;
  state_[6] = 0x1f83d9ab;
  state_[7] = 0x5be0cd19;
  bitlen_ = 0;
  datalen_ = 0;
}

void Sha256::transform(const uint8_t block[64]) {
  uint32_t w[64];
  for (int i = 0; i < 16; ++i) {
    w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) |
           (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
           (static_cast<uint32_t>(block[i * 4 + 2]) << 8) |
           static_cast<uint32_t>(block[i * 4 + 3]);
  }
  for (int i = 16; i < 64; ++i) {
    const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }

  uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
  uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
  for (int i = 0; i < 64; ++i) {
    const uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
    const uint32_t ch = (e & f) ^ ((~e) & g);
    const uint32_t temp1 = h + S1 + ch + kK[i] + w[i];
    const uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
    const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    const uint32_t temp2 = S0 + maj;
    h = g;
    g = f;
    f = e;
    e = d + temp1;
    d = c;
    c = b;
    b = a;
    a = temp1 + temp2;
  }
  state_[0] += a;
  state_[1] += b;
  state_[2] += c;
  state_[3] += d;
  state_[4] += e;
  state_[5] += f;
  state_[6] += g;
  state_[7] += h;
}

void Sha256::update(const void* data, size_t len) {
  const auto* bytes = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < len; ++i) {
    buffer_[datalen_++] = bytes[i];
    if (datalen_ == 64) {
      transform(buffer_);
      bitlen_ += 512;
      datalen_ = 0;
    }
  }
}

std::string Sha256::final_hex() {
  size_t i = datalen_;
  if (datalen_ < 56) {
    buffer_[i++] = 0x80;
    while (i < 56) buffer_[i++] = 0x00;
  } else {
    buffer_[i++] = 0x80;
    while (i < 64) buffer_[i++] = 0x00;
    transform(buffer_);
    std::memset(buffer_, 0, 56);
  }
  bitlen_ += static_cast<uint64_t>(datalen_) * 8ULL;
  for (int j = 0; j < 8; ++j) {
    buffer_[63 - j] = static_cast<uint8_t>((bitlen_ >> (j * 8)) & 0xFF);
  }
  transform(buffer_);

  char hex[65];
  for (int j = 0; j < 8; ++j) {
    std::snprintf(hex + j * 8, 9, "%08x", state_[j]);
  }
  hex[64] = '\0';
  reset();
  return std::string(hex);
}

std::string Sha256::hash_hex(const std::string& data) {
  Sha256 ctx;
  ctx.update(data.data(), data.size());
  return ctx.final_hex();
}

bool Sha256::hash_file(const std::string& path, std::string& hex_out) {
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs.is_open()) return false;
  Sha256 ctx;
  char buf[8192];
  while (ifs.good()) {
    ifs.read(buf, sizeof(buf));
    const std::streamsize n = ifs.gcount();
    if (n > 0) ctx.update(buf, static_cast<size_t>(n));
  }
  hex_out = ctx.final_hex();
  return true;
}

}  // namespace evi
