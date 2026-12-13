#include "store/csv_exporter.h"

#include <cstdio>
#include <sstream>

#include "common/posix_fs.h"

namespace evi {
namespace {
std::string csv_escape(const std::string& s) {
  bool need = false;
  for (char c : s) {
    if (c == ',' || c == '"' || c == '\n' || c == '\r') {
      need = true;
      break;
    }
  }
  if (!need) return s;
  std::string out = "\"";
  for (char c : s) {
    if (c == '"') out += "\"\"";
    else out.push_back(c);
  }
  out.push_back('"');
  return out;
}
}  // namespace

std::string export_records_csv(const std::vector<InspectionRecord>& records) {
  std::ostringstream oss;
  oss << "id,inspected_at,product_code,recipe_version,operator,shift,"
         "work_order,result,infer_ms,failure_reason,image_path\n";
  for (const auto& r : records) {
    char ms_buf[32];
    std::snprintf(ms_buf, sizeof(ms_buf), "%.2f", r.infer_ms);
    oss << r.id << "," << csv_escape(r.inspected_at) << ","
        << csv_escape(r.product_code) << "," << csv_escape(r.recipe_version)
        << "," << csv_escape(r.operator_name) << "," << csv_escape(r.shift)
        << "," << csv_escape(r.work_order) << "," << (r.pass ? "OK" : "NG")
        << "," << ms_buf << "," << csv_escape(r.failure_reason) << ","
        << csv_escape(r.image_path) << "\n";
  }
  return oss.str();
}

bool export_csv_file(const RecordStore& store, const RecordFilter& filter,
                     const std::string& out_path, std::string& err) {
  std::vector<InspectionRecord> rows;
  if (!store.query(filter, rows, err)) return false;
  if (!fs::write_file_atomic(out_path, export_records_csv(rows))) {
    err = "写入 CSV 失败: " + out_path;
    return false;
  }
  return true;
}

}  // namespace evi
