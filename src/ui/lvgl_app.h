#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include <opencv2/core.hpp>

#include "common/latency_stats.h"
#include "core/inspection_engine.h"
#include "core/recipe.h"
#include "hal/health_watchdog.h"
#include "lvgl.h"
#include "store/record_store.h"

namespace evi {

struct AppCallbacks {
  std::function<void(const std::string& op, const std::string& wo)> on_run_once;
  std::function<void(bool enabled)> on_toggle_continuous;
  std::function<void()> on_toggle_source;
  std::function<void()> on_silence_alarm;
  std::function<std::string()> on_export_csv;
  std::function<std::string()> on_check_ota;
  std::function<std::vector<InspectionRecord>(int pass_filter)> on_query_history;
};

// 1024x600 深色工业风全中文 LVGL 4 页签触屏 HMI：
// - 原生 16-bit RGB565 零缩放画布（640x468，640x480 源帧直接居中裁剪，零 cv::resize）
// - 所有后台线程仅通过 push_* 投递快照，由 LVGL 主线程 process_updates() 统一刷新控件
class LvglApp {
 public:
  LvglApp(int width = 1024, int height = 600);
  ~LvglApp() = default;

  void build(const std::string& version, const Recipe& recipe, AppCallbacks cbs);

  // 后台线程可安全调用的数据投递接口
  void push_preview_frame(const cv::Mat& bgr);
  void push_inspection_result(const InspectionResult& res, const YieldSummary& yield,
                              const LatencySnapshot& lat, size_t persist_depth);
  void push_health(const HealthStatus& health, const std::string& source_name);
  void push_recipe_meta(const std::string& product_code, const std::string& version);
  void push_yield_snapshot(const YieldSummary& yield, bool refresh_history = false);
  void push_toast(const std::string& msg);

  // 必须在 LVGL 主循环线程中定期调用（消耗待刷新快照并更新控件）
  void process_updates();

  // 供单元测试或自动化脚本切换页签与读取统计
  void select_tab(uint16_t index);
  uint64_t rendered_results() const { return rendered_results_.load(); }
  double preview_fps() const { return preview_fps_.load(std::memory_order_relaxed); }

 private:
  void build_top_bar(lv_obj_t* root);
  void build_main_tab(lv_obj_t* tab);
  void build_details_tab(lv_obj_t* tab);
  void build_history_tab(lv_obj_t* tab);
  void build_system_tab(lv_obj_t* tab);
  void update_canvas_pixels(const cv::Mat& bgr);
  void refresh_history_table(int pass_filter);

  int width_ = 1024;
  int height_ = 600;
  std::string version_ = "1.0.0";
  AppCallbacks cbs_;

  // 预览画布缓冲：640x468，与 640x480 相机 1:1 居中零缩放，按 LV_COLOR_DEPTH 自动适配字节数
  static constexpr int kCanvasW = 640;
  static constexpr int kCanvasH = 468;
  std::vector<uint8_t> canvas_buf_;
  lv_img_dsc_t canvas_dsc_{};

  // LVGL 控件句柄
  lv_obj_t* lbl_recipe_ = nullptr;
  lv_obj_t* lbl_health_ = nullptr;
  lv_obj_t* lbl_footer_ = nullptr;
  lv_obj_t* tabview_ = nullptr;
  lv_obj_t* img_preview_ = nullptr;
  lv_obj_t* lbl_fps_pill_ = nullptr;
  lv_obj_t* pnl_badge_ = nullptr;
  lv_obj_t* lbl_badge_ = nullptr;
  lv_obj_t* lbl_kpi_total_ = nullptr;
  lv_obj_t* lbl_kpi_ok_ = nullptr;
  lv_obj_t* lbl_kpi_ng_ = nullptr;
  lv_obj_t* bar_yield_ = nullptr;
  lv_obj_t* lbl_yield_pct_ = nullptr;
  lv_obj_t* btn_cont_ = nullptr;
  lv_obj_t* lbl_cont_btn_ = nullptr;
  lv_obj_t* lbl_src_btn_ = nullptr;
  lv_obj_t* ta_work_order_ = nullptr;
  lv_obj_t* keyboard_ = nullptr;
  lv_obj_t* tbl_details_ = nullptr;
  lv_obj_t* tbl_history_ = nullptr;
  lv_obj_t* lbl_sys_info_ = nullptr;
  lv_obj_t* lbl_logs_ = nullptr;

  bool continuous_on_ = false;
  int history_filter_ = -1;
  uint64_t freeze_until_ms_ = 0;

  // 实时预览 FPS 滑动统计
  uint64_t fps_window_start_ms_ = 0;
  uint32_t fps_window_frames_ = 0;
  std::atomic<double> preview_fps_{0.0};

  // 线程安全待更新缓冲
  mutable std::mutex mu_;
  cv::Mat pending_frame_;
  bool has_pending_frame_ = false;

  bool has_pending_result_ = false;
  InspectionResult pending_result_;
  YieldSummary pending_yield_;
  LatencySnapshot pending_lat_;
  size_t pending_persist_depth_ = 0;

  bool has_pending_health_ = false;
  HealthStatus pending_health_;
  std::string pending_source_name_;

  bool has_pending_recipe_ = false;
  std::string pending_prod_;
  std::string pending_ver_;

  bool has_pending_yield_only_ = false;
  YieldSummary pending_yield_only_;
  bool pending_refresh_history_ = false;

  std::string pending_toast_;
  std::atomic<uint64_t> rendered_results_{0};
};

}  // namespace evi
