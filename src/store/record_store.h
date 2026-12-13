#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include <sqlite3.h>

namespace evi {

struct InspectionRecord {
  int64_t id = 0;
  std::string inspected_at;
  uint64_t ts_ms = 0;
  std::string product_code;
  std::string recipe_version;
  std::string operator_name;
  std::string shift;
  std::string work_order;
  bool pass = false;
  std::string failure_reason;
  double infer_ms = 0.0;
  std::string image_path;
  std::string details_json;
};

struct RecordFilter {
  std::string product_code;
  int pass = -1;  // -1=全部, 1=OK, 0=NG
  std::string shift;
  std::string work_order;
  int limit = 100;
};

struct YieldSummary {
  uint64_t total = 0;
  uint64_t ok = 0;
  uint64_t ng = 0;
  double yield_pct = 0.0;
};

// SQLite WAL 模式检测记录仓储，全量参数化绑定，杜绝 SQL 注入。
class RecordStore {
 public:
  RecordStore() = default;
  ~RecordStore();
  RecordStore(const RecordStore&) = delete;
  RecordStore& operator=(const RecordStore&) = delete;

  bool open(const std::string& db_path, std::string& err);
  void close();

  bool insert(const InspectionRecord& rec, int64_t* out_id, std::string& err);
  bool query(const RecordFilter& filter, std::vector<InspectionRecord>& out,
             std::string& err) const;
  YieldSummary yield_summary(const std::string& product_code = "") const;

 private:
  bool exec_locked(const char* sql, std::string& err);

  mutable std::mutex mu_;
  sqlite3* db_ = nullptr;
  sqlite3_stmt* st_insert_ = nullptr;
};

}  // namespace evi
