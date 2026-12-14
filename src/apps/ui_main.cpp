#include <signal.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>
#include <opencv2/imgcodecs.hpp>

#include "common/clock.h"
#include "common/latency_stats.h"
#include "common/logger.h"
#include "common/posix_fs.h"
#include "core/inspection_engine.h"
#include "core/recipe.h"
#include "hal/camera_folder.h"
#include "hal/camera_v4l2.h"
#include "hal/evdev_input.h"
#include "hal/fbdev_display.h"
#include "hal/frame_ring.h"
#include "hal/health_watchdog.h"
#include "hal/ota_manager.h"
#include "hal/sysfs_io.h"
#include "net/http_ops_server.h"
#include "store/csv_exporter.h"
#include "store/persist_worker.h"
#include "store/record_store.h"
#include "ui/lvgl_app.h"

namespace {
volatile sig_atomic_t g_stop = 0;
void on_sig(int) { g_stop = 1; }
}  // namespace

int main(int argc, char** argv) {
  std::string cfg_path = "config/inspector.json";
  bool force_headless = false;
  std::string dump_ui_path;
  int max_seconds = 0;

  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--config" && i + 1 < argc) cfg_path = argv[++i];
    else if (a == "--headless") force_headless = true;
    else if (a == "--dump-ui" && i + 1 < argc) dump_ui_path = argv[++i];
    else if (a == "--seconds" && i + 1 < argc) max_seconds = std::atoi(argv[++i]);
  }

  ::signal(SIGINT, on_sig);
  ::signal(SIGTERM, on_sig);
  ::signal(SIGPIPE, SIG_IGN);

  nlohmann::json cfg = nlohmann::json::object();
  std::string cfg_text;
  if (evi::fs::read_file(cfg_path, cfg_text)) {
    try {
      cfg = nlohmann::json::parse(cfg_text);
    } catch (const std::exception& e) {
      std::fprintf(stderr, "config parse error: %s\n", e.what());
      return 2;
    }
  }

  evi::OtaConfig ota_cfg;
  if (cfg.contains("ota") && cfg["ota"].is_object()) {
    ota_cfg.base_dir = cfg["ota"].value("base_dir", ota_cfg.base_dir);
    ota_cfg.server_host = cfg["ota"].value("server_host", ota_cfg.server_host);
    ota_cfg.server_port = cfg["ota"].value("server_port", ota_cfg.server_port);
  }
  std::string version = cfg.value("version", std::string("1.0.0"));
  {
    std::string cur_target;
    const std::string cur_link = evi::fs::join(ota_cfg.base_dir, "current");
    if (evi::fs::read_symlink(cur_link, cur_target)) {
      const size_t pos = cur_target.rfind("/v");
      if (pos != std::string::npos && pos + 2 < cur_target.size()) {
        version = cur_target.substr(pos + 2);
      }
    }
  }
  const std::string recipe_path =
      cfg.value("recipe_path", std::string("config/recipes/default_pcb.json"));
  const std::string db_path = cfg.value("db_path", std::string("data/inspector.db"));
  const std::string log_file = cfg.value("log_file", std::string("data/inspector.log"));

  evi::Logger::instance().init(evi::LogLevel::Info, log_file);
  EVI_LOG_INFO("app", "Edge Vision Inspector v%s 启动中...", version.c_str());

  // 1. OTA 启动回滚检查
  ota_cfg.current_version = version;
  evi::OtaManager ota(ota_cfg);
  std::string rollback_info;
  if (ota.check_and_rollback_on_boot(rollback_info)) {
    return 43;
  }

  // 2. 加载配方与打开 SQLite WAL 存储
  auto active_recipe = std::make_shared<evi::Recipe>();
  std::string err;
  if (!evi::load_recipe_file(recipe_path, *active_recipe, err)) {
    EVI_LOG_ERROR("app", "配方加载失败: %s", err.c_str());
    return 2;
  }
  std::mutex recipe_mu;

  evi::RecordStore store;
  if (!store.open(db_path, err)) {
    EVI_LOG_ERROR("app", "数据库打开失败: %s", err.c_str());
    return 3;
  }

  // 3. 初始化看门狗、持久化单写线程与外设 IO
  evi::HealthConfig hc;
  if (cfg.contains("health") && cfg["health"].is_object()) {
    hc.data_dir = cfg["health"].value("data_dir", hc.data_dir);
    hc.gateway_ip = cfg["health"].value("gateway_ip", hc.gateway_ip);
    hc.watchdog_path = cfg["health"].value("watchdog_path", hc.watchdog_path);
    hc.check_interval_ms = cfg["health"].value("check_interval_ms", hc.check_interval_ms);
    hc.heartbeat_timeout_ms =
        cfg["health"].value("heartbeat_timeout_ms", hc.heartbeat_timeout_ms);
  }
  evi::HealthWatchdog watchdog(hc);
  const int hb_ui = watchdog.register_thread("ui");
  const int hb_cap = watchdog.register_thread("capture");
  const int hb_db = watchdog.register_thread("persist");
  watchdog.start();

  evi::PersistWorker persist(64);
  persist.start(&store, [&] { watchdog.beat(hb_db); });

  evi::IoConfig io_cfg;
  if (cfg.contains("io") && cfg["io"].is_object()) {
    io_cfg.led_path = cfg["io"].value("led_path", io_cfg.led_path);
    io_cfg.buzzer_path = cfg["io"].value("buzzer_path", io_cfg.buzzer_path);
    io_cfg.key_device = cfg["io"].value("key_device", io_cfg.key_device);
    io_cfg.key_code = cfg["io"].value("key_code", io_cfg.key_code);
    io_cfg.ng_alarm_threshold =
        cfg["io"].value("ng_alarm_threshold", io_cfg.ng_alarm_threshold);
  }
  evi::SysfsIoController io(io_cfg);

  // 4. 初始化 LVGL + fbdev + evdev
  lv_init();
  const int disp_w = cfg.contains("display") ? cfg["display"].value("width", 1024) : 1024;
  const int disp_h = cfg.contains("display") ? cfg["display"].value("height", 600) : 600;
  const std::string fb_path =
      cfg.contains("display") ? cfg["display"].value("fbdev", std::string("/dev/fb0"))
                              : "/dev/fb0";
  const std::string touch_dev =
      cfg.contains("display") ? cfg["display"].value("touch_device", std::string("auto"))
                              : "auto";
  evi::FbdevDisplay display(fb_path, disp_w, disp_h, force_headless);
  if (!display.init()) {
    EVI_LOG_ERROR("app", "显示初始化失败");
    return 4;
  }
  evi::EvdevTouch touch(touch_dev, display.width(), display.height());
  touch.init();

  // 5. 采集源（优先 V4L2，无设备自动回退本地样本目录）
  std::string cam_dev = "auto";
  int cam_w = 640, cam_h = 480, cam_fps = 30;
  std::vector<std::string> sample_dirs = {"data/samples/ok", "data/samples/ng"};
  if (cfg.contains("camera") && cfg["camera"].is_object()) {
    cam_dev = cfg["camera"].value("device", cam_dev);
    cam_w = cfg["camera"].value("width", cam_w);
    cam_h = cfg["camera"].value("height", cam_h);
    cam_fps = cfg["camera"].value("fps", cam_fps);
    if (cfg["camera"].contains("sample_dirs") && cfg["camera"]["sample_dirs"].is_array()) {
      sample_dirs.clear();
      for (const auto& s : cfg["camera"]["sample_dirs"]) {
        sample_dirs.push_back(s.get<std::string>());
      }
    }
  }

  evi::V4l2CameraSource v4l2_cam(cam_dev, cam_w, cam_h, cam_fps);
  evi::FolderImageSource folder_cam(sample_dirs);
  std::atomic<bool> use_v4l2{false};
  std::atomic<bool> toggle_source_req{false};

  evi::FrameSlot frame_slot;
  evi::InspectionEngine engine;
  evi::LatencyStats lat_stats(200);
  evi::LvglApp ui(display.width(), display.height());

  // 权威内存良率统计（启动及切换配方时从 SQLite 校准，避免与异步 PersistWorker 竞态双计/漏计）
  std::mutex yield_mu;
  evi::YieldSummary live_yield = store.yield_summary(active_recipe->product_code);

  std::mutex snap_mu;
  cv::Mat latest_annotated;
  std::atomic<bool> continuous{false};
  std::atomic<bool> trigger_pending{false};
  std::mutex trig_mu;
  std::string trig_op = "op1";
  std::string trig_wo = "WO-2026-001";

  // 异步 OTA 后台线程状态（防重入，避免在 LVGL 主线程同步阻塞网络导致界面卡死或看门狗超时）
  std::atomic<bool> ota_busy{false};
  std::mutex ota_th_mu;
  std::thread ota_thread;

  auto request_inspect = [&](const std::string& op, const std::string& wo) {
    {
      std::lock_guard<std::mutex> lock(trig_mu);
      trig_op = op;
      trig_wo = wo;
    }
    trigger_pending.store(true);
  };

  io.start([&] { request_inspect("key0", "WO-KEY0"); });

  std::atomic<int> exit_code{0};
  evi::AppCallbacks cbs;
  cbs.on_run_once = request_inspect;
  cbs.on_toggle_continuous = [&](bool on) { continuous.store(on); };
  cbs.on_toggle_source = [&] {
    toggle_source_req.store(true);
    ui.push_toast("正在切换输入源...");
  };
  cbs.on_silence_alarm = [&] { io.silence_alarm(); };
  cbs.on_export_csv = [&] {
    std::string e;
    const std::string p = "data/export_" + std::to_string(evi::wall_clock_ms()) + ".csv";
    return evi::export_csv_file(store, evi::RecordFilter{}, p, e)
               ? ("已导出: " + p)
               : ("导出失败: " + e);
  };
  cbs.on_check_ota = [&]() -> std::string {
    if (ota_busy.exchange(true)) {
      return "正在检查更新，请稍候...";
    }
    std::lock_guard<std::mutex> lock(ota_th_mu);
    if (ota_thread.joinable()) ota_thread.join();
    ota_thread = std::thread([&] {
      evi::OtaManifest m;
      std::string e;
      if (!ota.fetch_manifest(m, e)) {
        ui.push_toast("检查更新失败: " + e);
      } else if (m.version == version) {
        ui.push_toast("已是最新版本 v" + version);
      } else if (!ota.apply_update(m, e)) {
        ui.push_toast("升级失败: " + e);
      } else {
        ui.push_toast("v" + m.version + " 已就绪，正在重启...");
        exit_code.store(42);
        g_stop = 1;
      }
      ota_busy.store(false);
    });
    return "正在后台检查更新...";
  };
  cbs.on_query_history = [&](int pf) {
    evi::RecordFilter f;
    f.pass = pf;
    f.limit = 25;
    std::vector<evi::InspectionRecord> rows;
    std::string e;
    store.query(f, rows, e);
    return rows;
  };

  ui.build(version, *active_recipe, std::move(cbs));
  {
    std::lock_guard<std::mutex> lock(yield_mu);
    ui.push_yield_snapshot(live_yield, true);
  }

  // 6. 启动采集线程（独占管理 v4l2_cam 与 folder_cam 生命周期，杜绝跨线程 close/grab 竞态）
  std::atomic<bool> stop_threads{false};
  std::thread cap_thread([&] {
    bool v4l2_mode = (!force_headless && v4l2_cam.open());
    if (!v4l2_mode) {
      folder_cam.open();
    }
    use_v4l2.store(v4l2_mode);

    while (!stop_threads.load()) {
      if (toggle_source_req.exchange(false)) {
        if (v4l2_mode) {
          v4l2_cam.close();
          folder_cam.open();
          v4l2_mode = false;
          use_v4l2.store(false);
          ui.push_toast("已切换输入源: 样本");
        } else if (!force_headless && v4l2_cam.open()) {
          folder_cam.close();
          v4l2_mode = true;
          use_v4l2.store(true);
          ui.push_toast("已切换输入源: 相机");
        } else {
          ui.push_toast("未检测到相机，保持样本模式");
        }
      }

      cv::Mat frame;
      bool ok = v4l2_mode ? v4l2_cam.grab(frame) : folder_cam.grab(frame);
      if (ok && !frame.empty()) {
        frame_slot.publish(frame, evi::now_us());
        ui.push_preview_frame(frame);
      }
      watchdog.beat(hb_cap);
      if (!v4l2_mode) {
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
      } else if (!ok) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    }
    v4l2_cam.close();
    folder_cam.close();
  });

  // 7. 启动检测推理快路径线程
  std::thread inspect_thread([&] {
    uint64_t last_cont_ms = 0;
    while (!stop_threads.load()) {
      const bool due_cont = continuous.load() && (evi::now_ms() - last_cont_ms >= 500);
      if (!trigger_pending.exchange(false) && !due_cont) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        continue;
      }
      last_cont_ms = evi::now_ms();
      auto pkt = frame_slot.latest();
      if (!pkt || pkt->bgr.empty()) continue;

      std::shared_ptr<evi::Recipe> r;
      {
        std::lock_guard<std::mutex> lock(recipe_mu);
        r = active_recipe;
      }
      const auto res = engine.evaluate(*r, pkt->bgr);
      lat_stats.add_ms(res.infer_ms);
      io.on_inspection_result(res.pass);
      {
        std::lock_guard<std::mutex> lock(snap_mu);
        latest_annotated = res.annotated_bgr.clone();
      }

      std::string op, wo;
      {
        std::lock_guard<std::mutex> lock(trig_mu);
        op = trig_op;
        wo = trig_wo;
      }
      const uint64_t ts = evi::wall_clock_ms();
      evi::PersistJob job;
      job.record.inspected_at = evi::format_timestamp(ts);
      job.record.ts_ms = ts;
      job.record.product_code = r->product_code;
      job.record.recipe_version = r->recipe_version;
      job.record.operator_name = op;
      job.record.shift = "day";
      job.record.work_order = wo;
      job.record.pass = res.pass;
      job.record.failure_reason = res.failure_reason;
      job.record.infer_ms = res.infer_ms;
      job.record.details_json = evi::serialize_details_json(res.items);
      job.save_cfg = r->image_save;
      job.image_bgr = res.annotated_bgr;
      persist.enqueue(std::move(job));

      evi::YieldSummary y;
      {
        std::lock_guard<std::mutex> lock(yield_mu);
        live_yield.total += 1;
        if (res.pass) live_yield.ok += 1;
        else live_yield.ng += 1;
        live_yield.yield_pct =
            live_yield.total > 0
                ? 100.0 * static_cast<double>(live_yield.ok) /
                      static_cast<double>(live_yield.total)
                : 0.0;
        y = live_yield;
      }
      ui.push_inspection_result(res, y, lat_stats.snapshot(), persist.queue_depth());
    }
  });

  // 8. 启动内置 :8080 HTTP 运维服务
  std::unique_ptr<evi::HttpOpsServer> http_srv;
  const bool http_on = cfg.contains("http") ? cfg["http"].value("enable", true) : true;
  if (http_on && dump_ui_path.empty()) {
    const std::string bind =
        cfg.contains("http") ? cfg["http"].value("bind_addr", std::string("0.0.0.0")) : "0.0.0.0";
    const int port = cfg.contains("http") ? cfg["http"].value("port", 8080) : 8080;
    const std::string tok =
        cfg.contains("http") ? cfg["http"].value("token", std::string()) : "";
    http_srv = std::make_unique<evi::HttpOpsServer>(
        bind, port, tok, [&](const evi::HttpRequest& req) {
          evi::HttpResponse resp;
          if (req.method == "GET" && req.path == "/api/status") {
            const auto hs = watchdog.status();
            const auto ls = lat_stats.snapshot();
            std::shared_ptr<evi::Recipe> r;
            {
              std::lock_guard<std::mutex> lock(recipe_mu);
              r = active_recipe;
            }
            evi::YieldSummary y;
            {
              std::lock_guard<std::mutex> lock(yield_mu);
              y = live_yield;
            }
            nlohmann::json j = {
                {"version", version},
                {"product_code", r->product_code},
                {"recipe_version", r->recipe_version},
                {"preview_fps", ui.preview_fps()},
                {"yield", {{"total", y.total}, {"ok", y.ok}, {"ng", y.ng}, {"pct", y.yield_pct}}},
                {"infer_ms", {{"avg", ls.avg_ms}, {"p50", ls.p50_ms}, {"p95", ls.p95_ms}, {"max", ls.max_ms}}},
                {"persist", {{"queue", persist.queue_depth()}, {"written", persist.written_count()}, {"dropped", persist.dropped_count()}}},
                {"health", {{"disk_pct", hs.disk_usage_pct}, {"net_ok", hs.network_ok}, {"wdt_feeds", hs.feed_count}, {"all_alive", hs.all_threads_alive}}},
            };
            resp.body = j.dump(2);
          } else if (req.method == "GET" && req.path == "/api/snapshot.jpg") {
            cv::Mat img;
            {
              std::lock_guard<std::mutex> lock(snap_mu);
              img = latest_annotated.clone();
            }
            if (img.empty()) {
              auto pkt = frame_slot.latest();
              if (pkt) img = pkt->bgr;
            }
            if (img.empty()) {
              resp.status = 404;
              resp.body = "{\"ok\":false,\"error\":\"no frame\"}";
            } else {
              std::vector<uint8_t> buf;
              cv::imencode(".jpg", img, buf);
              resp.content_type = "image/jpeg";
              resp.body.assign(reinterpret_cast<const char*>(buf.data()), buf.size());
            }
          } else if (req.method == "GET" && req.path == "/api/export.csv") {
            std::vector<evi::InspectionRecord> rows;
            std::string e;
            store.query(evi::RecordFilter{}, rows, e);
            resp.content_type = "text/csv; charset=utf-8";
            resp.body = evi::export_records_csv(rows);
          } else if (req.method == "POST" && req.path == "/api/recipe") {
            auto next = std::make_shared<evi::Recipe>();
            std::string e;
            if (!evi::parse_recipe_json(req.body, *next, e)) {
              resp.status = 400;
              resp.body = nlohmann::json{{"ok", false}, {"error", e}}.dump();
            } else {
              {
                std::lock_guard<std::mutex> lock(recipe_mu);
                active_recipe = next;
              }
              evi::YieldSummary next_y = store.yield_summary(next->product_code);
              {
                std::lock_guard<std::mutex> lock(yield_mu);
                live_yield = next_y;
              }
              ui.push_recipe_meta(next->product_code, next->recipe_version);
              ui.push_yield_snapshot(next_y, true);
              resp.body = "{\"ok\":true}";
            }
          } else if (req.method == "POST" && req.path == "/api/inspect") {
            request_inspect("http", "WO-HTTP");
            resp.status = 202;
            resp.body = "{\"ok\":true}";
          } else if (req.method == "POST" && req.path == "/api/time") {
            try {
              const auto j = nlohmann::json::parse(req.body);
              const uint64_t target_ms = j.at("epoch_ms").get<uint64_t>();
              evi::sync_wall_clock_ms(target_ms);
              resp.body = "{\"ok\":true}";
            } catch (const std::exception& e) {
              resp.status = 400;
              resp.body = nlohmann::json{{"ok", false}, {"error", e.what()}}.dump();
            }
          } else {
            resp.status = 404;
            resp.body = "{\"ok\":false,\"error\":\"not found\"}";
          }
          return resp;
        });
    std::string herr;
    if (http_srv->start(herr)) {
      EVI_LOG_INFO("http", "运维接口已监听 %s:%d", bind.c_str(), http_srv->port());
    } else {
      EVI_LOG_WARN("http", "HTTP 启动失败: %s", herr.c_str());
      http_srv.reset();
    }
  }

  // 9. LVGL 主渲染循环
  const uint64_t start_ms = evi::now_ms();
  uint64_t last_health_push = 0;
  bool ota_committed = false;

  if (!dump_ui_path.empty()) {
    // 离屏演示截图模式：等待首帧到达 -> 触发一次检测 -> 渲染 -> 导出 PNG
    for (int i = 0; i < 40 && !frame_slot.latest(); ++i) {
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    request_inspect("demo", "WO-2026-001");
    for (int i = 0; i < 60; ++i) {
      lv_tick_inc(20);
      ui.push_health(watchdog.status(), use_v4l2.load() ? "相机" : "样本");
      ui.process_updates();
      lv_timer_handler();
      if (ui.rendered_results() >= 1 && i > 10) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    display.save_png(dump_ui_path);
    EVI_LOG_INFO("app", "已导出离屏 UI 截图至 %s", dump_ui_path.c_str());
  } else {
    uint64_t last_tick_ms = evi::now_ms();
    while (g_stop == 0) {
      const uint64_t now = evi::now_ms();
      const uint32_t dt = static_cast<uint32_t>(now > last_tick_ms ? (now - last_tick_ms) : 1);
      last_tick_ms = now;
      lv_tick_inc(dt);
      ui.process_updates();
      const uint32_t next_ms = lv_timer_handler();
      watchdog.beat(hb_ui);

      if (now - last_health_push >= 1000) {
        last_health_push = now;
        ui.push_health(watchdog.status(), use_v4l2.load() ? "相机" : "样本");
      }
      if (!ota_committed && now - start_ms >= 5000) {
        std::string cerr;
        ota.mark_committed(cerr);
        ota_committed = true;
      }
      if (max_seconds > 0 && now - start_ms >= static_cast<uint64_t>(max_seconds) * 1000ULL) {
        break;
      }
      const uint32_t sleep_ms = next_ms < 2 ? 2 : (next_ms > 8 ? 8 : next_ms);
      std::this_thread::sleep_for(std::chrono::milliseconds(sleep_ms));
    }
  }

  stop_threads.store(true);
  if (http_srv) http_srv->stop();
  if (cap_thread.joinable()) cap_thread.join();
  if (inspect_thread.joinable()) inspect_thread.join();
  {
    std::lock_guard<std::mutex> lock(ota_th_mu);
    if (ota_thread.joinable()) ota_thread.join();
  }
  io.stop();
  persist.stop();
  watchdog.stop();
  store.close();
  display.close();
  touch.close();
  return exit_code.load();
}
