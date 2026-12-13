#include <cmath>
#include <cstdio>
#include <string>

#include "common/clock.h"
#include "common/latency_stats.h"
#include "common/logger.h"
#include "common/posix_fs.h"
#include "common/sha256.h"
#include "test_assert.h"

int main() {
  const std::string h_abc = evi::Sha256::hash_hex("abc");
  EVI_CHECK(h_abc ==
            "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  const std::string h_empty = evi::Sha256::hash_hex("");
  EVI_CHECK(h_empty ==
            "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

  const std::string base = "/tmp/evi_test_common";
  EVI_CHECK(evi::fs::mkdir_p(base + "/a/b"));
  const std::string f1 = base + "/a/b/hello.txt";
  EVI_CHECK(evi::fs::write_file_atomic(f1, "abc"));
  std::string content;
  EVI_CHECK(evi::fs::read_file(f1, content) && content == "abc");
  std::string file_hash;
  EVI_CHECK(evi::Sha256::hash_file(f1, file_hash) && file_hash == h_abc);

  const std::string lnk = base + "/current";
  EVI_CHECK(evi::fs::atomic_symlink("v1", lnk));
  std::string target;
  EVI_CHECK(evi::fs::read_symlink(lnk, target) && target == "v1");
  EVI_CHECK(evi::fs::atomic_symlink("v2", lnk));
  EVI_CHECK(evi::fs::read_symlink(lnk, target) && target == "v2");

  const int pct = evi::fs::disk_usage_percent("/tmp");
  EVI_CHECK(pct >= 0 && pct <= 100);

  const std::string log_path = base + "/test.log";
  evi::Logger::instance().init(evi::LogLevel::Info, log_path, 4096, 20);
  EVI_LOG_INFO("test", "hello %d", 42);
  auto lines = evi::Logger::instance().recent_lines(5);
  EVI_CHECK(!lines.empty());
  EVI_CHECK(lines.back().find("hello 42") != std::string::npos);

  evi::LatencyStats stats(100);
  for (int i = 1; i <= 100; ++i) stats.add_ms(static_cast<double>(i));
  auto snap = stats.snapshot();
  EVI_CHECK(snap.count == 100);
  EVI_CHECK(std::fabs(snap.avg_ms - 50.5) < 1e-6);
  EVI_CHECK(snap.p50_ms >= 49.0 && snap.p50_ms <= 51.0);
  EVI_CHECK(snap.p95_ms >= 94.0 && snap.p95_ms <= 96.0);
  EVI_CHECK(std::fabs(snap.max_ms - 100.0) < 1e-6);

  const std::string ts = evi::format_timestamp(evi::wall_clock_ms());
  EVI_CHECK(ts.size() == 19 && ts[4] == '-' && ts[10] == ' ' && ts[13] == ':');

  std::printf("[PASS] test_common\n");
  return 0;
}
