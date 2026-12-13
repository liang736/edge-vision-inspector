#include <cstdio>
#include <string>
#include <vector>

#include <opencv2/imgcodecs.hpp>

#include "common/clock.h"
#include "common/posix_fs.h"
#include "core/inspection_engine.h"
#include "core/recipe.h"
#include "store/csv_exporter.h"
#include "store/image_store.h"
#include "store/record_store.h"

namespace {
void print_usage() {
  std::printf(
      "Usage:\n"
      "  inspector_cli detect <image|dir> [--recipe <json>] [--db <path>] "
      "[--operator <name>] [--shift <day|night>] [--work-order <wo>]\n"
      "  inspector_cli query [--db <path>] [--product <code>] [--result ok|ng] [--limit N]\n"
      "  inspector_cli export <out.csv> [--db <path>] [--limit N]\n"
      "  inspector_cli selftest\n");
}
}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    print_usage();
    return 1;
  }
  const std::string cmd = argv[1];
  std::string recipe_path = "config/recipes/default_pcb.json";
  std::string db_path = "data/inspector.db";
  std::string op_name = "cli";
  std::string shift = "day";
  std::string work_order = "WO-001";
  std::string product_filter;
  int pass_filter = -1;
  int limit = 50;

  for (int i = 2; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--recipe" && i + 1 < argc) recipe_path = argv[++i];
    else if (a == "--db" && i + 1 < argc) db_path = argv[++i];
    else if (a == "--operator" && i + 1 < argc) op_name = argv[++i];
    else if (a == "--shift" && i + 1 < argc) shift = argv[++i];
    else if (a == "--work-order" && i + 1 < argc) work_order = argv[++i];
    else if (a == "--product" && i + 1 < argc) product_filter = argv[++i];
    else if (a == "--result" && i + 1 < argc) {
      const std::string v = argv[++i];
      if (v == "ok" || v == "OK") pass_filter = 1;
      else if (v == "ng" || v == "NG") pass_filter = 0;
    } else if (a == "--limit" && i + 1 < argc) {
      limit = std::atoi(argv[++i]);
    }
  }

  if (cmd == "selftest") {
    evi::Recipe r;
    std::string err;
    if (!evi::load_recipe_file(recipe_path, r, err)) {
      std::fprintf(stderr, "selftest failed: %s\n", err.c_str());
      return 2;
    }
    std::printf("selftest OK: recipe=%s v%s checkpoints=%zu\n",
                r.product_code.c_str(), r.recipe_version.c_str(),
                r.checkpoints.size());
    return 0;
  }

  if (cmd == "detect") {
    if (argc < 3) {
      print_usage();
      return 1;
    }
    const std::string input = argv[2];
    evi::Recipe recipe;
    std::string err;
    if (!evi::load_recipe_file(recipe_path, recipe, err)) {
      std::fprintf(stderr, "recipe error: %s\n", err.c_str());
      return 2;
    }
    evi::RecordStore store;
    if (!store.open(db_path, err)) {
      std::fprintf(stderr, "db error: %s\n", err.c_str());
      return 3;
    }
    std::vector<std::string> files;
    if (evi::fs::is_directory(input)) {
      files = evi::fs::list_files(input, {".jpg", ".jpeg", ".png", ".bmp"});
    } else {
      files.push_back(input);
    }
    if (files.empty()) {
      std::fprintf(stderr, "no images found at %s\n", input.c_str());
      return 4;
    }
    evi::InspectionEngine engine;
    evi::ImageStore img_store;
    int ok_cnt = 0, ng_cnt = 0;
    for (const auto& f : files) {
      cv::Mat bgr = cv::imread(f, cv::IMREAD_COLOR);
      const auto res = engine.evaluate(recipe, bgr);
      const uint64_t ts = evi::wall_clock_ms();
      evi::InspectionRecord rec;
      rec.inspected_at = evi::format_timestamp(ts);
      rec.ts_ms = ts;
      rec.product_code = recipe.product_code;
      rec.recipe_version = recipe.recipe_version;
      rec.operator_name = op_name;
      rec.shift = shift;
      rec.work_order = work_order;
      rec.pass = res.pass;
      rec.failure_reason = res.failure_reason;
      rec.infer_ms = res.infer_ms;
      rec.details_json = evi::serialize_details_json(res.items);
      rec.image_path = img_store.save_image(recipe.image_save, res.annotated_bgr,
                                            recipe.product_code, res.pass, ts);
      store.insert(rec, nullptr, err);
      if (res.pass) ++ok_cnt;
      else ++ng_cnt;
      std::printf("[%s] %.2f ms  %s  %s\n", res.pass ? "OK" : "NG", res.infer_ms,
                  f.c_str(), res.failure_reason.c_str());
    }
    std::printf("Summary: total=%d ok=%d ng=%d\n", ok_cnt + ng_cnt, ok_cnt, ng_cnt);
    return 0;
  }

  if (cmd == "query") {
    evi::RecordStore store;
    std::string err;
    if (!store.open(db_path, err)) {
      std::fprintf(stderr, "db error: %s\n", err.c_str());
      return 3;
    }
    evi::RecordFilter f;
    f.product_code = product_filter;
    f.pass = pass_filter;
    f.limit = limit;
    std::vector<evi::InspectionRecord> rows;
    if (!store.query(f, rows, err)) {
      std::fprintf(stderr, "query error: %s\n", err.c_str());
      return 4;
    }
    for (const auto& r : rows) {
      std::printf("#%lld %s %s [%s] %.2fms %s\n",
                  static_cast<long long>(r.id), r.inspected_at.c_str(),
                  r.product_code.c_str(), r.pass ? "OK" : "NG", r.infer_ms,
                  r.failure_reason.c_str());
    }
    return 0;
  }

  if (cmd == "export") {
    if (argc < 3) {
      print_usage();
      return 1;
    }
    const std::string out_csv = argv[2];
    evi::RecordStore store;
    std::string err;
    if (!store.open(db_path, err)) {
      std::fprintf(stderr, "db error: %s\n", err.c_str());
      return 3;
    }
    evi::RecordFilter f;
    f.limit = limit;
    if (!evi::export_csv_file(store, f, out_csv, err)) {
      std::fprintf(stderr, "export error: %s\n", err.c_str());
      return 4;
    }
    std::printf("Exported CSV to %s\n", out_csv.c_str());
    return 0;
  }

  print_usage();
  return 1;
}
