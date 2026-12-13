#include "ui/lvgl_app.h"

#include <cstdio>
#include <cstring>

#include <opencv2/imgproc.hpp>

#include "common/clock.h"
#include "common/logger.h"

namespace evi {

LvglApp::LvglApp(int width, int height) : width_(width), height_(height) {
  canvas_buf_.assign(static_cast<size_t>(kCanvasW * kCanvasH * 4), 24);
  std::memset(&canvas_dsc_, 0, sizeof(canvas_dsc_));
  canvas_dsc_.header.always_zero = 0;
  canvas_dsc_.header.w = kCanvasW;
  canvas_dsc_.header.h = kCanvasH;
  canvas_dsc_.header.cf = LV_IMG_CF_TRUE_COLOR;
  canvas_dsc_.data_size = static_cast<uint32_t>(canvas_buf_.size());
  canvas_dsc_.data = canvas_buf_.data();
}

void LvglApp::build(const std::string& version, const Recipe& recipe,
                    AppCallbacks cbs) {
  version_ = version;
  cbs_ = std::move(cbs);

  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_hex(0x0b1120), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  build_top_bar(scr);

  // 4 页签主体区域 (y=44, h=516)
  tabview_ = lv_tabview_create(scr, LV_DIR_TOP, 40);
  lv_obj_set_pos(tabview_, 0, 44);
  lv_obj_set_size(tabview_, width_, height_ - 82);
  lv_obj_set_style_bg_color(tabview_, lv_color_hex(0x0f172a), 0);

  lv_obj_t* t_main = lv_tabview_add_tab(tabview_, "Inspect");
  lv_obj_t* t_details = lv_tabview_add_tab(tabview_, "Details");
  lv_obj_t* t_history = lv_tabview_add_tab(tabview_, "History");
  lv_obj_t* t_sys = lv_tabview_add_tab(tabview_, "System");

  build_main_tab(t_main);
  build_details_tab(t_details);
  build_history_tab(t_history);
  build_system_tab(t_sys);

  // 底部状态条 (y=562, h=38)
  lv_obj_t* footer = lv_obj_create(scr);
  lv_obj_set_pos(footer, 0, height_ - 38);
  lv_obj_set_size(footer, width_, 38);
  lv_obj_set_style_bg_color(footer, lv_color_hex(0x111827), 0);
  lv_obj_set_style_border_width(footer, 0, 0);
  lv_obj_set_style_radius(footer, 0, 0);
  lv_obj_set_style_pad_all(footer, 6, 0);
  lv_obj_clear_flag(footer, LV_OBJ_FLAG_SCROLLABLE);

  lbl_footer_ = lv_label_create(footer);
  lv_label_set_text(lbl_footer_, "Ready | HTTP Ops :8080 | Persist Queue: 0");
  lv_obj_set_style_text_color(lbl_footer_, lv_color_hex(0x94a3b8), 0);
  lv_obj_set_style_text_font(lbl_footer_, &lv_font_montserrat_14, 0);
  lv_obj_align(lbl_footer_, LV_ALIGN_LEFT_MID, 8, 0);

  // 弹出式 LVGL 原生键盘（默认隐藏，点击工单框时显示）
  keyboard_ = lv_keyboard_create(scr);
  lv_obj_set_size(keyboard_, width_, 220);
  lv_obj_align(keyboard_, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_add_flag(keyboard_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(
      keyboard_,
      [](lv_event_t* e) {
        auto* kb = lv_event_get_target(e);
        if (lv_event_get_code(e) == LV_EVENT_READY ||
            lv_event_get_code(e) == LV_EVENT_CANCEL) {
          lv_obj_add_flag(kb, LV_OBJ_FLAG_HIDDEN);
        }
      },
      LV_EVENT_ALL, nullptr);

  push_recipe_meta(recipe.product_code, recipe.recipe_version);
  process_updates();
}

void LvglApp::build_top_bar(lv_obj_t* root) {
  lv_obj_t* bar = lv_obj_create(root);
  lv_obj_set_pos(bar, 0, 0);
  lv_obj_set_size(bar, width_, 44);
  lv_obj_set_style_bg_color(bar, lv_color_hex(0x1e293b), 0);
  lv_obj_set_style_border_width(bar, 0, 0);
  lv_obj_set_style_radius(bar, 0, 0);
  lv_obj_set_style_pad_hor(bar, 12, 0);
  lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* title = lv_label_create(bar);
  lv_label_set_text_fmt(title, "EDGE VISION INSPECTOR  v%s", version_.c_str());
  lv_obj_set_style_text_color(title, lv_color_hex(0x38bdf8), 0);
  lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);
  lv_obj_align(title, LV_ALIGN_LEFT_MID, 0, 0);

  lbl_recipe_ = lv_label_create(bar);
  lv_label_set_text(lbl_recipe_, "Recipe: --");
  lv_obj_set_style_text_color(lbl_recipe_, lv_color_hex(0xe2e8f0), 0);
  lv_obj_set_style_text_font(lbl_recipe_, &lv_font_montserrat_14, 0);
  lv_obj_align(lbl_recipe_, LV_ALIGN_CENTER, -30, 0);

  lbl_health_ = lv_label_create(bar);
  lv_label_set_text(lbl_health_, "DISK --% | NET -- | WDT --");
  lv_obj_set_style_text_color(lbl_health_, lv_color_hex(0xa7f3d0), 0);
  lv_obj_set_style_text_font(lbl_health_, &lv_font_montserrat_14, 0);
  lv_obj_align(lbl_health_, LV_ALIGN_RIGHT_MID, 0, 0);
}

void LvglApp::build_main_tab(lv_obj_t* tab) {
  lv_obj_set_style_pad_all(tab, 8, 0);
  lv_obj_clear_flag(tab, LV_OBJ_FLAG_SCROLLABLE);

  // 左侧预览/结果画布
  lv_obj_t* frame_box = lv_obj_create(tab);
  lv_obj_set_pos(frame_box, 0, 0);
  lv_obj_set_size(frame_box, kCanvasW + 8, kCanvasH + 8);
  lv_obj_set_style_bg_color(frame_box, lv_color_hex(0x020617), 0);
  lv_obj_set_style_border_color(frame_box, lv_color_hex(0x334155), 0);
  lv_obj_set_style_border_width(frame_box, 2, 0);
  lv_obj_set_style_pad_all(frame_box, 2, 0);
  lv_obj_clear_flag(frame_box, LV_OBJ_FLAG_SCROLLABLE);

  img_preview_ = lv_img_create(frame_box);
  lv_img_set_src(img_preview_, &canvas_dsc_);
  lv_obj_center(img_preview_);

  // 右侧控制面板
  lv_obj_t* panel = lv_obj_create(tab);
  lv_obj_set_pos(panel, kCanvasW + 18, 0);
  lv_obj_set_size(panel, width_ - kCanvasW - 36, kCanvasH + 8);
  lv_obj_set_style_bg_color(panel, lv_color_hex(0x111827), 0);
  lv_obj_set_style_border_color(panel, lv_color_hex(0x334155), 0);
  lv_obj_set_style_pad_all(panel, 10, 0);
  lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(panel, 8, 0);
  lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

  // OK/NG 结果大横幅
  pnl_badge_ = lv_obj_create(panel);
  lv_obj_set_size(pnl_badge_, LV_PCT(100), 54);
  lv_obj_set_style_bg_color(pnl_badge_, lv_color_hex(0x1e293b), 0);
  lv_obj_set_style_border_width(pnl_badge_, 2, 0);
  lv_obj_set_style_border_color(pnl_badge_, lv_color_hex(0x475569), 0);
  lv_obj_clear_flag(pnl_badge_, LV_OBJ_FLAG_SCROLLABLE);

  lbl_badge_ = lv_label_create(pnl_badge_);
  lv_label_set_text(lbl_badge_, "STANDBY");
  lv_obj_set_style_text_font(lbl_badge_, &lv_font_montserrat_24, 0);
  lv_obj_set_style_text_color(lbl_badge_, lv_color_hex(0xf8fafc), 0);
  lv_obj_center(lbl_badge_);

  // 良率统计行
  lbl_yield_ = lv_label_create(panel);
  lv_label_set_text(lbl_yield_, "Total: 0  OK: 0  NG: 0  Yield: --%");
  lv_obj_set_style_text_font(lbl_yield_, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(lbl_yield_, lv_color_hex(0xcbd5e1), 0);

  // 工单号输入框（点击唤起 LVGL 原生键盘）
  ta_work_order_ = lv_textarea_create(panel);
  lv_obj_set_size(ta_work_order_, LV_PCT(100), 38);
  lv_textarea_set_one_line(ta_work_order_, true);
  lv_textarea_set_text(ta_work_order_, "WO-2026-001");
  lv_obj_add_event_cb(
      ta_work_order_,
      [](lv_event_t* e) {
        auto* self = static_cast<LvglApp*>(lv_event_get_user_data(e));
        if (lv_event_get_code(e) == LV_EVENT_CLICKED && self->keyboard_) {
          lv_keyboard_set_textarea(self->keyboard_, self->ta_work_order_);
          lv_obj_clear_flag(self->keyboard_, LV_OBJ_FLAG_HIDDEN);
          lv_obj_move_foreground(self->keyboard_);
        }
      },
      LV_EVENT_CLICKED, this);

  auto make_btn = [&](const char* txt, uint32_t hex_color,
                      lv_event_cb_t cb) -> lv_obj_t* {
    lv_obj_t* btn = lv_btn_create(panel);
    lv_obj_set_size(btn, LV_PCT(100), 42);
    lv_obj_set_style_bg_color(btn, lv_color_hex(hex_color), 0);
    lv_obj_t* lbl = lv_label_create(btn);
    lv_label_set_text(lbl, txt);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_center(lbl);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, this);
    return lbl;
  };

  make_btn("Run Inspection", 0x2563eb, [](lv_event_t* e) {
    auto* self = static_cast<LvglApp*>(lv_event_get_user_data(e));
    if (self->cbs_.on_run_once) {
      const char* wo = lv_textarea_get_text(self->ta_work_order_);
      self->cbs_.on_run_once("op1", wo ? wo : "WO-001");
    }
  });

  lbl_cont_btn_ = make_btn("Continuous: OFF", 0x334155, [](lv_event_t* e) {
    auto* self = static_cast<LvglApp*>(lv_event_get_user_data(e));
    self->continuous_on_ = !self->continuous_on_;
    lv_label_set_text(self->lbl_cont_btn_,
                      self->continuous_on_ ? "Continuous: ON" : "Continuous: OFF");
    if (self->cbs_.on_toggle_continuous) {
      self->cbs_.on_toggle_continuous(self->continuous_on_);
    }
  });

  lbl_src_btn_ = make_btn("Source: Auto", 0x0f766e, [](lv_event_t* e) {
    auto* self = static_cast<LvglApp*>(lv_event_get_user_data(e));
    if (self->cbs_.on_toggle_source) self->cbs_.on_toggle_source();
  });

  make_btn("Silence Alarm", 0xb45309, [](lv_event_t* e) {
    auto* self = static_cast<LvglApp*>(lv_event_get_user_data(e));
    if (self->cbs_.on_silence_alarm) self->cbs_.on_silence_alarm();
  });

  make_btn("Check OTA Update", 0x4338ca, [](lv_event_t* e) {
    auto* self = static_cast<LvglApp*>(lv_event_get_user_data(e));
    if (self->cbs_.on_check_ota) {
      self->push_toast(self->cbs_.on_check_ota());
    }
  });
}

void LvglApp::build_details_tab(lv_obj_t* tab) {
  tbl_details_ = lv_table_create(tab);
  lv_obj_set_size(tbl_details_, LV_PCT(100), LV_PCT(100));
  lv_table_set_col_cnt(tbl_details_, 4);
  lv_table_set_col_width(tbl_details_, 0, 210);
  lv_table_set_col_width(tbl_details_, 1, 180);
  lv_table_set_col_width(tbl_details_, 2, 100);
  lv_table_set_col_width(tbl_details_, 3, 460);
  lv_table_set_cell_value(tbl_details_, 0, 0, "Checkpoint");
  lv_table_set_cell_value(tbl_details_, 0, 1, "Rule Type");
  lv_table_set_cell_value(tbl_details_, 0, 2, "Status");
  lv_table_set_cell_value(tbl_details_, 0, 3, "Measured Detail");
}

void LvglApp::build_history_tab(lv_obj_t* tab) {
  lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(tab, 8, 0);

  lv_obj_t* row = lv_obj_create(tab);
  lv_obj_set_size(row, LV_PCT(100), 46);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(row, 10, 0);
  lv_obj_set_style_pad_all(row, 4, 0);
  lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(row, 0, 0);

  auto add_hbtn = [&](const char* label, lv_event_cb_t cb) {
    lv_obj_t* b = lv_btn_create(row);
    lv_obj_set_size(b, 130, 36);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text(l, label);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
  };
  add_hbtn("All", [](lv_event_t* e) {
    auto* s = static_cast<LvglApp*>(lv_event_get_user_data(e));
    s->refresh_history_table(-1);
  });
  add_hbtn("OK Only", [](lv_event_t* e) {
    auto* s = static_cast<LvglApp*>(lv_event_get_user_data(e));
    s->refresh_history_table(1);
  });
  add_hbtn("NG Only", [](lv_event_t* e) {
    auto* s = static_cast<LvglApp*>(lv_event_get_user_data(e));
    s->refresh_history_table(0);
  });
  add_hbtn("Export CSV", [](lv_event_t* e) {
    auto* s = static_cast<LvglApp*>(lv_event_get_user_data(e));
    if (s->cbs_.on_export_csv) s->push_toast(s->cbs_.on_export_csv());
  });

  tbl_history_ = lv_table_create(tab);
  lv_obj_set_size(tbl_history_, LV_PCT(100), 380);
  lv_table_set_col_cnt(tbl_history_, 5);
  lv_table_set_col_width(tbl_history_, 0, 70);
  lv_table_set_col_width(tbl_history_, 1, 190);
  lv_table_set_col_width(tbl_history_, 2, 110);
  lv_table_set_col_width(tbl_history_, 3, 95);
  lv_table_set_col_width(tbl_history_, 4, 480);
  lv_table_set_cell_value(tbl_history_, 0, 0, "ID");
  lv_table_set_cell_value(tbl_history_, 0, 1, "Time");
  lv_table_set_cell_value(tbl_history_, 0, 2, "Result");
  lv_table_set_cell_value(tbl_history_, 0, 3, "Infer ms");
  lv_table_set_cell_value(tbl_history_, 0, 4, "Reason");
}

void LvglApp::build_system_tab(lv_obj_t* tab) {
  lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(tab, 8, 0);

  lbl_sys_info_ = lv_label_create(tab);
  lv_label_set_text(lbl_sys_info_, "System Health: initializing...");
  lv_obj_set_style_text_color(lbl_sys_info_, lv_color_hex(0x38bdf8), 0);

  lbl_logs_ = lv_label_create(tab);
  lv_obj_set_width(lbl_logs_, LV_PCT(100));
  lv_label_set_text(lbl_logs_, "Logs will appear here.");
  lv_obj_set_style_text_font(lbl_logs_, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(lbl_logs_, lv_color_hex(0xcbd5e1), 0);
}

void LvglApp::refresh_history_table(int pass_filter) {
  history_filter_ = pass_filter;
  if (!cbs_.on_query_history || !tbl_history_) return;
  const auto rows = cbs_.on_query_history(pass_filter);
  const uint16_t count = static_cast<uint16_t>(rows.size() > 25 ? 25 : rows.size());
  lv_table_set_row_cnt(tbl_history_, static_cast<uint16_t>(count + 1));
  for (uint16_t i = 0; i < count; ++i) {
    const auto& r = rows[i];
    char ms_s[24];
    std::snprintf(ms_s, sizeof(ms_s), "%.1f", r.infer_ms);
    lv_table_set_cell_value_fmt(tbl_history_, i + 1, 0, "%lld",
                                static_cast<long long>(r.id));
    lv_table_set_cell_value(tbl_history_, i + 1, 1, r.inspected_at.c_str());
    lv_table_set_cell_value(tbl_history_, i + 1, 2, r.pass ? "OK" : "NG");
    lv_table_set_cell_value(tbl_history_, i + 1, 3, ms_s);
    lv_table_set_cell_value(tbl_history_, i + 1, 4,
                            r.failure_reason.empty() ? "-" : r.failure_reason.c_str());
  }
}

void LvglApp::update_canvas_pixels(const cv::Mat& bgr) {
  if (bgr.empty() || !img_preview_) return;
  cv::Mat resized, bgra;
  if (bgr.cols == kCanvasW && bgr.rows == kCanvasH) {
    resized = bgr;
  } else {
    cv::resize(bgr, resized, cv::Size(kCanvasW, kCanvasH), 0, 0, cv::INTER_LINEAR);
  }
  if (resized.channels() == 1) {
    cv::cvtColor(resized, bgra, cv::COLOR_GRAY2BGRA);
  } else {
    cv::cvtColor(resized, bgra, cv::COLOR_BGR2BGRA);
  }
  std::memcpy(canvas_buf_.data(), bgra.data, canvas_buf_.size());
  lv_obj_invalidate(img_preview_);
}

void LvglApp::push_preview_frame(const cv::Mat& bgr) {
  std::lock_guard<std::mutex> lock(mu_);
  pending_frame_ = bgr;
  has_pending_frame_ = true;
}

void LvglApp::push_inspection_result(const InspectionResult& res,
                                     const YieldSummary& yield,
                                     const LatencySnapshot& lat,
                                     size_t persist_depth) {
  std::lock_guard<std::mutex> lock(mu_);
  pending_result_ = res;
  pending_yield_ = yield;
  pending_lat_ = lat;
  pending_persist_depth_ = persist_depth;
  has_pending_result_ = true;
}

void LvglApp::push_health(const HealthStatus& health,
                          const std::string& source_name) {
  std::lock_guard<std::mutex> lock(mu_);
  pending_health_ = health;
  pending_source_name_ = source_name;
  has_pending_health_ = true;
}

void LvglApp::push_recipe_meta(const std::string& product_code,
                               const std::string& version) {
  std::lock_guard<std::mutex> lock(mu_);
  pending_prod_ = product_code;
  pending_ver_ = version;
  has_pending_recipe_ = true;
}

void LvglApp::push_toast(const std::string& msg) {
  std::lock_guard<std::mutex> lock(mu_);
  pending_toast_ = msg;
}

void LvglApp::select_tab(uint16_t index) {
  if (tabview_) lv_tabview_set_act(tabview_, index, LV_ANIM_OFF);
}

void LvglApp::process_updates() {
  cv::Mat frame;
  bool got_frame = false;
  bool got_res = false;
  InspectionResult res;
  YieldSummary yield;
  LatencySnapshot lat;
  size_t persist_depth = 0;
  bool got_health = false;
  HealthStatus health;
  std::string src_name;
  bool got_recipe = false;
  std::string prod, ver, toast;

  {
    std::lock_guard<std::mutex> lock(mu_);
    if (has_pending_frame_) {
      frame = pending_frame_;
      has_pending_frame_ = false;
      got_frame = true;
    }
    if (has_pending_result_) {
      res = pending_result_;
      yield = pending_yield_;
      lat = pending_lat_;
      persist_depth = pending_persist_depth_;
      has_pending_result_ = false;
      got_res = true;
    }
    if (has_pending_health_) {
      health = pending_health_;
      src_name = pending_source_name_;
      has_pending_health_ = false;
      got_health = true;
    }
    if (has_pending_recipe_) {
      prod = pending_prod_;
      ver = pending_ver_;
      has_pending_recipe_ = false;
      got_recipe = true;
    }
    if (!pending_toast_.empty()) {
      toast = std::move(pending_toast_);
      pending_toast_.clear();
    }
  }

  if (got_recipe && lbl_recipe_) {
    lv_label_set_text_fmt(lbl_recipe_, "Recipe: %s v%s", prod.c_str(), ver.c_str());
  }

  if (got_res) {
    rendered_results_.fetch_add(1, std::memory_order_relaxed);
    freeze_until_ms_ = now_ms() + 1200;
    if (!res.annotated_bgr.empty()) update_canvas_pixels(res.annotated_bgr);

    const uint32_t col = res.pass ? 0x10b981 : 0xef4444;
    if (pnl_badge_) lv_obj_set_style_border_color(pnl_badge_, lv_color_hex(col), 0);
    if (lbl_badge_) {
      char btxt[64];
      std::snprintf(btxt, sizeof(btxt), "%s  %.1f ms",
                    res.pass ? "PASS [OK]" : "FAIL [NG]", res.infer_ms);
      lv_label_set_text(lbl_badge_, btxt);
      lv_obj_set_style_text_color(lbl_badge_, lv_color_hex(col), 0);
    }
    if (lbl_yield_) {
      char ytxt[128];
      std::snprintf(ytxt, sizeof(ytxt),
                    "Total:%llu OK:%llu NG:%llu Yield:%.1f%% (P95:%.1fms)",
                    static_cast<unsigned long long>(yield.total),
                    static_cast<unsigned long long>(yield.ok),
                    static_cast<unsigned long long>(yield.ng), yield.yield_pct,
                    lat.p95_ms);
      lv_label_set_text(lbl_yield_, ytxt);
    }
    if (tbl_details_) {
      const uint16_t n = static_cast<uint16_t>(res.items.size());
      lv_table_set_row_cnt(tbl_details_, static_cast<uint16_t>(n + 1));
      for (uint16_t i = 0; i < n; ++i) {
        lv_table_set_cell_value(tbl_details_, i + 1, 0, res.items[i].name.c_str());
        lv_table_set_cell_value(tbl_details_, i + 1, 1, res.items[i].type.c_str());
        lv_table_set_cell_value(tbl_details_, i + 1, 2,
                                res.items[i].pass ? "OK" : "NG");
        lv_table_set_cell_value(tbl_details_, i + 1, 3, res.items[i].detail.c_str());
      }
    }
    if (lbl_footer_) {
      char ftxt[128];
      std::snprintf(ftxt, sizeof(ftxt),
                    "Last: %s (%.1f ms) | HTTP Ops :8080 | Persist Queue: %zu",
                    res.pass ? "OK" : "NG", res.infer_ms, persist_depth);
      lv_label_set_text(lbl_footer_, ftxt);
    }
    refresh_history_table(history_filter_);
  } else if (got_frame && now_ms() >= freeze_until_ms_) {
    update_canvas_pixels(frame);
  }

  if (got_health) {
    if (lbl_health_) {
      lv_label_set_text_fmt(lbl_health_, "DISK %d%% | NET %s | WDT %s | %s",
                            health.disk_usage_pct, health.network_ok ? "OK" : "DOWN",
                            health.all_threads_alive ? "OK" : "STALL",
                            format_timestamp(wall_clock_ms()).substr(11).c_str());
    }
    if (lbl_src_btn_ && !src_name.empty()) {
      lv_label_set_text_fmt(lbl_src_btn_, "Source: %s", src_name.c_str());
    }
    if (lbl_sys_info_) {
      lv_label_set_text_fmt(
          lbl_sys_info_,
          "Disk: %d%% | Network: %s | Watchdog Feeds: %llu | Threads: %s",
          health.disk_usage_pct, health.network_ok ? "UP" : "DOWN",
          static_cast<unsigned long long>(health.feed_count),
          health.all_threads_alive ? "ALL ALIVE" : health.stalled_thread.c_str());
    }
    if (lbl_logs_) {
      const auto lines = Logger::instance().recent_lines(14);
      std::string joined;
      for (const auto& ln : lines) {
        joined += ln;
        joined.push_back('\n');
      }
      lv_label_set_text(lbl_logs_, joined.c_str());
    }
  }

  if (!toast.empty() && lbl_footer_) {
    lv_label_set_text(lbl_footer_, toast.c_str());
  }
}

}  // namespace evi
