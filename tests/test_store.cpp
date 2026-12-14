#include <unistd.h>

#include <cstdio>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "common/clock.h"
#include "common/posix_fs.h"
#include "store/csv_exporter.h"
#include "store/persist_worker.h"
#include "store/record_store.h"
#include "test_assert.h"

int main() {
  const std::string dir = "/tmp/evi_test_store";
  const std::string db_path = dir + "/test.db";
  ::unlink(db_path.c_str());
  ::unlink((db_path + "-wal").c_str());
  ::unlink((db_path + "-shm").c_str());

  evi::RecordStore store;
  std::string err;
  EVI_CHECK(store.open(db_path, err));

  // 1. 插入与多条件参数化查询
  for (int i = 0; i < 4; ++i) {
    evi::InspectionRecord r;
    r.inspected_at = evi::format_timestamp(evi::wall_clock_ms());
    r.ts_ms = evi::wall_clock_ms() + static_cast<uint64_t>(i);
    r.product_code = "PCB-A01";
    r.recipe_version = "1.0.0";
    r.operator_name = "op1";
    r.shift = "day";
    r.work_order = "WO-001";
    r.pass = (i != 2);
    r.failure_reason = r.pass ? "" : "logo_match: score=0.41";
    r.infer_ms = 24.5;
    r.details_json = "[]";
    int64_t id = 0;
    EVI_CHECK(store.insert(r, &id, err) && id > 0);
  }

  evi::RecordFilter f;
  f.product_code = "PCB-A01";
  f.pass = 0;
  std::vector<evi::InspectionRecord> ng_rows;
  EVI_CHECK(store.query(f, ng_rows, err));
  EVI_CHECK(ng_rows.size() == 1);

  const auto y = store.yield_summary("PCB-A01");
  EVI_CHECK(y.total == 4 && y.ok == 3 && y.ng == 1);

  // 2. CSV 导出
  const std::string csv_path = dir + "/export.csv";
  EVI_CHECK(evi::export_csv_file(store, evi::RecordFilter{}, csv_path, err));
  std::string csv_text;
  EVI_CHECK(evi::fs::read_file(csv_path, csv_text));
  EVI_CHECK(csv_text.find("PCB-A01") != std::string::npos);

  // 3. Review Focus: PersistWorker 队列满载不阻塞且准确计 dropped_count
  {
    evi::PersistWorker capped(4);
    for (int i = 0; i < 10; ++i) {
      evi::PersistJob j;
      j.record.product_code = "CAP";
      j.record.ts_ms = static_cast<uint64_t>(i);
      capped.enqueue(std::move(j));
    }
    EVI_CHECK(capped.queue_depth() == 4);
    EVI_CHECK(capped.dropped_count() == 6);
  }

  // 4. 异步落盘全流程验证
  evi::PersistWorker worker(64);
  worker.start(&store);
  cv::Mat img(120, 160, CV_8UC3, cv::Scalar(20, 100, 40));
  for (int i = 0; i < 3; ++i) {
    evi::PersistJob j;
    j.record.inspected_at = evi::format_timestamp(evi::wall_clock_ms());
    j.record.ts_ms = evi::wall_clock_ms() + static_cast<uint64_t>(100 + i);
    j.record.product_code = "PCB-ASYNC";
    j.record.recipe_version = "1.0.0";
    j.record.pass = (i != 1);
    j.record.details_json = "[]";
    j.save_cfg.policy = "ng_only";
    j.save_cfg.root_dir = dir + "/caps";
    j.image_bgr = img;
    EVI_CHECK(worker.enqueue(std::move(j)));
  }
  worker.stop();
  EVI_CHECK(worker.written_count() == 3);

  evi::RecordFilter f2;
  f2.product_code = "PCB-ASYNC";
  std::vector<evi::InspectionRecord> async_rows;
  EVI_CHECK(store.query(f2, async_rows, err) && async_rows.size() == 3);
  int saved_images = 0;
  for (const auto& row : async_rows) {
    if (!row.image_path.empty() && evi::fs::exists(row.image_path)) ++saved_images;
  }
  EVI_CHECK(saved_images == 1);  // ng_only 仅保存 1 张 NG 图

  // 5. 回归测试：同毫秒连续保存图片文件名唯一不覆盖
  evi::ImageStore direct_store;
  evi::ImageSaveCfg all_cfg;
  all_cfg.policy = "all";
  all_cfg.root_dir = dir + "/same_ms";
  const std::string p1 = direct_store.save_image(all_cfg, img, "PCB-S", false, 1700000000000ULL);
  const std::string p2 = direct_store.save_image(all_cfg, img, "PCB-S", false, 1700000000000ULL);
  EVI_CHECK(!p1.empty() && !p2.empty() && p1 != p2);
  EVI_CHECK(evi::fs::exists(p1) && evi::fs::exists(p2));

  std::printf("[PASS] test_store\n");
  return 0;
}
