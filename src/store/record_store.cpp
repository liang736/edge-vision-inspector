#include "store/record_store.h"

#include "common/posix_fs.h"

namespace evi {
namespace {
std::string col_text(sqlite3_stmt* st, int idx) {
  const unsigned char* p = sqlite3_column_text(st, idx);
  return p ? reinterpret_cast<const char*>(p) : std::string();
}
}  // namespace

RecordStore::~RecordStore() { close(); }

bool RecordStore::exec_locked(const char* sql, std::string& err) {
  char* msg = nullptr;
  const int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &msg);
  if (rc != SQLITE_OK) {
    err = msg ? msg : sqlite3_errmsg(db_);
    if (msg) sqlite3_free(msg);
    return false;
  }
  return true;
}

bool RecordStore::open(const std::string& db_path, std::string& err) {
  std::lock_guard<std::mutex> lock(mu_);
  if (db_ != nullptr) return true;
  if (!fs::mkdir_p(fs::dirname(db_path))) {
    err = "无法创建数据库目录: " + fs::dirname(db_path);
    return false;
  }
  if (sqlite3_open(db_path.c_str(), &db_) != SQLITE_OK) {
    err = std::string("sqlite3_open 失败: ") + (db_ ? sqlite3_errmsg(db_) : "oom");
    if (db_) {
      sqlite3_close(db_);
      db_ = nullptr;
    }
    return false;
  }
  sqlite3_busy_timeout(db_, 2000);
  if (!exec_locked("PRAGMA journal_mode=WAL;", err)) return false;
  if (!exec_locked("PRAGMA synchronous=NORMAL;", err)) return false;
  if (!exec_locked(
          "CREATE TABLE IF NOT EXISTS inspection_records ("
          " id INTEGER PRIMARY KEY AUTOINCREMENT,"
          " inspected_at TEXT NOT NULL,"
          " ts_ms INTEGER NOT NULL,"
          " product_code TEXT NOT NULL,"
          " recipe_version TEXT NOT NULL,"
          " operator_name TEXT NOT NULL,"
          " shift TEXT NOT NULL,"
          " work_order TEXT NOT NULL,"
          " pass INTEGER NOT NULL,"
          " failure_reason TEXT NOT NULL,"
          " infer_ms REAL NOT NULL,"
          " image_path TEXT NOT NULL,"
          " details_json TEXT NOT NULL);",
          err)) {
    return false;
  }
  if (!exec_locked(
          "CREATE INDEX IF NOT EXISTS idx_records_ts ON inspection_records(ts_ms DESC);",
          err)) {
    return false;
  }
  if (!exec_locked(
          "CREATE INDEX IF NOT EXISTS idx_records_prod_pass"
          " ON inspection_records(product_code, pass, ts_ms DESC);",
          err)) {
    return false;
  }
  const char* insert_sql =
      "INSERT INTO inspection_records ("
      " inspected_at, ts_ms, product_code, recipe_version, operator_name,"
      " shift, work_order, pass, failure_reason, infer_ms, image_path, details_json)"
      " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
  if (sqlite3_prepare_v2(db_, insert_sql, -1, &st_insert_, nullptr) != SQLITE_OK) {
    err = std::string("prepare insert 失败: ") + sqlite3_errmsg(db_);
    return false;
  }
  return true;
}

void RecordStore::close() {
  std::lock_guard<std::mutex> lock(mu_);
  if (st_insert_ != nullptr) {
    sqlite3_finalize(st_insert_);
    st_insert_ = nullptr;
  }
  if (db_ != nullptr) {
    sqlite3_close(db_);
    db_ = nullptr;
  }
}

bool RecordStore::insert(const InspectionRecord& rec, int64_t* out_id,
                         std::string& err) {
  std::lock_guard<std::mutex> lock(mu_);
  if (db_ == nullptr || st_insert_ == nullptr) {
    err = "数据库未打开";
    return false;
  }
  sqlite3_reset(st_insert_);
  sqlite3_clear_bindings(st_insert_);
  sqlite3_bind_text(st_insert_, 1, rec.inspected_at.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(st_insert_, 2, static_cast<sqlite3_int64>(rec.ts_ms));
  sqlite3_bind_text(st_insert_, 3, rec.product_code.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st_insert_, 4, rec.recipe_version.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st_insert_, 5, rec.operator_name.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st_insert_, 6, rec.shift.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st_insert_, 7, rec.work_order.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(st_insert_, 8, rec.pass ? 1 : 0);
  sqlite3_bind_text(st_insert_, 9, rec.failure_reason.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_double(st_insert_, 10, rec.infer_ms);
  sqlite3_bind_text(st_insert_, 11, rec.image_path.c_str(), -1, SQLITE_TRANSIENT);
  sqlite3_bind_text(st_insert_, 12, rec.details_json.c_str(), -1, SQLITE_TRANSIENT);

  const int rc = sqlite3_step(st_insert_);
  sqlite3_reset(st_insert_);
  if (rc != SQLITE_DONE) {
    err = std::string("insert 失败: ") + sqlite3_errmsg(db_);
    return false;
  }
  if (out_id != nullptr) *out_id = sqlite3_last_insert_rowid(db_);
  return true;
}

bool RecordStore::query(const RecordFilter& filter,
                        std::vector<InspectionRecord>& out,
                        std::string& err) const {
  out.clear();
  std::lock_guard<std::mutex> lock(mu_);
  if (db_ == nullptr) {
    err = "数据库未打开";
    return false;
  }

  std::string sql =
      "SELECT id, inspected_at, ts_ms, product_code, recipe_version,"
      " operator_name, shift, work_order, pass, failure_reason, infer_ms,"
      " image_path, details_json FROM inspection_records WHERE 1=1";
  if (!filter.product_code.empty()) sql += " AND product_code=?";
  if (filter.pass == 0 || filter.pass == 1) sql += " AND pass=?";
  if (!filter.shift.empty()) sql += " AND shift=?";
  if (!filter.work_order.empty()) sql += " AND work_order=?";
  sql += " ORDER BY id DESC LIMIT ?;";

  sqlite3_stmt* st = nullptr;
  if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) {
    err = std::string("prepare query 失败: ") + sqlite3_errmsg(db_);
    return false;
  }
  int idx = 1;
  if (!filter.product_code.empty()) {
    sqlite3_bind_text(st, idx++, filter.product_code.c_str(), -1, SQLITE_TRANSIENT);
  }
  if (filter.pass == 0 || filter.pass == 1) {
    sqlite3_bind_int(st, idx++, filter.pass);
  }
  if (!filter.shift.empty()) {
    sqlite3_bind_text(st, idx++, filter.shift.c_str(), -1, SQLITE_TRANSIENT);
  }
  if (!filter.work_order.empty()) {
    sqlite3_bind_text(st, idx++, filter.work_order.c_str(), -1, SQLITE_TRANSIENT);
  }
  sqlite3_bind_int(st, idx++, filter.limit > 0 ? filter.limit : 100);

  while (sqlite3_step(st) == SQLITE_ROW) {
    InspectionRecord r;
    r.id = sqlite3_column_int64(st, 0);
    r.inspected_at = col_text(st, 1);
    r.ts_ms = static_cast<uint64_t>(sqlite3_column_int64(st, 2));
    r.product_code = col_text(st, 3);
    r.recipe_version = col_text(st, 4);
    r.operator_name = col_text(st, 5);
    r.shift = col_text(st, 6);
    r.work_order = col_text(st, 7);
    r.pass = sqlite3_column_int(st, 8) != 0;
    r.failure_reason = col_text(st, 9);
    r.infer_ms = sqlite3_column_double(st, 10);
    r.image_path = col_text(st, 11);
    r.details_json = col_text(st, 12);
    out.push_back(std::move(r));
  }
  sqlite3_finalize(st);
  return true;
}

YieldSummary RecordStore::yield_summary(const std::string& product_code) const {
  YieldSummary s;
  std::lock_guard<std::mutex> lock(mu_);
  if (db_ == nullptr) return s;
  std::string sql =
      "SELECT COUNT(*), COALESCE(SUM(CASE WHEN pass=1 THEN 1 ELSE 0 END), 0)"
      " FROM inspection_records";
  if (!product_code.empty()) sql += " WHERE product_code=?";
  sql += ";";

  sqlite3_stmt* st = nullptr;
  if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return s;
  if (!product_code.empty()) {
    sqlite3_bind_text(st, 1, product_code.c_str(), -1, SQLITE_TRANSIENT);
  }
  if (sqlite3_step(st) == SQLITE_ROW) {
    s.total = static_cast<uint64_t>(sqlite3_column_int64(st, 0));
    s.ok = static_cast<uint64_t>(sqlite3_column_int64(st, 1));
    s.ng = s.total >= s.ok ? (s.total - s.ok) : 0;
    if (s.total > 0) {
      s.yield_pct = 100.0 * static_cast<double>(s.ok) / static_cast<double>(s.total);
    }
  }
  sqlite3_finalize(st);
  return s;
}

}  // namespace evi
