#include "ui/lvgl_app.h"

#include <cstdio>
#include <cstring>

#include <opencv2/imgproc.hpp>

#include "common/clock.h"
#include "common/logger.h"
#include "ui/zh_fonts.h"

namespace evi {
namespace {

constexpr size_t kPixelBytes = sizeof(lv_color_t);

const char* rule_type_zh(const std::string& type) {
  if (type == "mean_gray") return "均值灰度";
  if (type == "template_match") return "模板匹配";
  if (type == "color_area") return "颜色面积";
  if (type == "edge_contour") return "边缘轮廓";
  if (type == "position_offset") return "定位偏移";
  return type.c_str();
}

void style_card(lv_obj_t* obj, uint32_t bg_hex = 0x11192c,
                uint32_t border_hex = 0x1e2d4a, int radius = 8) {
  lv_obj_set_style_bg_color(obj, lv_color_hex(bg_hex), 0);
  lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(obj, lv_color_hex(border_hex), 0);
  lv_obj_set_style_border_width(obj, 1, 0);
  lv_obj_set_style_radius(obj, radius, 0);
}

}  // namespace

LvglApp::LvglApp(int width, int height) : width_(width), height_(height) {
  canvas_buf_.assign(static_cast<size_t>(kCanvasW * kCanvasH) * kPixelBytes, 0);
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
  lv_obj_set_style_bg_color(scr, lv_color_hex(0x090e1a), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_set_style_text_font(scr, &font_zh_16, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

  build_top_bar(scr);

  // 4 页签主体区域 (y=42, h=528)
  tabview_ = lv_tabview_create(scr, LV_DIR_TOP, 38);
  lv_obj_set_pos(tabview_, 0, 42);
  lv_obj_set_size(tabview_, width_, height_ - 72);
  lv_obj_set_style_bg_color(tabview_, lv_color_hex(0x090e1a), 0);

  // 美化页签栏
  lv_obj_t* tab_btns = lv_tabview_get_tab_btns(tabview_);
  lv_obj_set_style_bg_color(tab_btns, lv_color_hex(0x0f172a), 0);
  lv_obj_set_style_text_color(tab_btns, lv_color_hex(0x94a3b8), 0);
  lv_obj_set_style_text_font(tab_btns, &font_zh_16, 0);
  lv_obj_set_style_border_side(tab_btns, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(tab_btns, 1, 0);
  lv_obj_set_style_border_color(tab_btns, lv_color_hex(0x1e293b), 0);
  lv_obj_set_style_bg_color(tab_btns, lv_color_hex(0x172554),
                            LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_text_color(tab_btns, lv_color_hex(0x38bdf8),
                              LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_border_side(tab_btns, LV_BORDER_SIDE_BOTTOM,
                               LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_border_width(tab_btns, 3,
                                LV_PART_ITEMS | LV_STATE_CHECKED);
  lv_obj_set_style_border_color(tab_btns, lv_color_hex(0x38bdf8),
                                LV_PART_ITEMS | LV_STATE_CHECKED);

  // 禁用页签内容区滑动，避免和触屏按钮冲突并减少无效重绘
  lv_obj_t* tab_content = lv_tabview_get_content(tabview_);
  lv_obj_clear_flag(tab_content, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* t_main = lv_tabview_add_tab(tabview_, "实时检测");
  lv_obj_t* t_details = lv_tabview_add_tab(tabview_, "结果明细");
  lv_obj_t* t_history = lv_tabview_add_tab(tabview_, "历史记录");
  lv_obj_t* t_sys = lv_tabview_add_tab(tabview_, "系统运维");

  build_main_tab(t_main);
  build_details_tab(t_details);
  build_history_tab(t_history);
  build_system_tab(t_sys);

  // 底部状态条 (y=570, h=30)
  lv_obj_t* footer = lv_obj_create(scr);
  lv_obj_set_pos(footer, 0, height_ - 30);
  lv_obj_set_size(footer, width_, 30);
  lv_obj_set_style_bg_color(footer, lv_color_hex(0x0d1424), 0);
  lv_obj_set_style_border_side(footer, LV_BORDER_SIDE_TOP, 0);
  lv_obj_set_style_border_width(footer, 1, 0);
  lv_obj_set_style_border_color(footer, lv_color_hex(0x1e293b), 0);
  lv_obj_set_style_radius(footer, 0, 0);
  lv_obj_set_style_pad_hor(footer, 12, 0);
  lv_obj_set_style_pad_ver(footer, 0, 0);
  lv_obj_clear_flag(footer, LV_OBJ_FLAG_SCROLLABLE);

  lbl_footer_ = lv_label_create(footer);
  lv_label_set_text(lbl_footer_, "系统就绪 | 运维接口 :8080 | 落盘队列: 0");
  lv_obj_set_style_text_color(lbl_footer_, lv_color_hex(0x94a3b8), 0);
  lv_obj_set_style_text_font(lbl_footer_, &font_zh_14, 0);
  lv_obj_align(lbl_footer_, LV_ALIGN_LEFT_MID, 0, 0);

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
  lv_obj_set_size(bar, width_, 42);
  lv_obj_set_style_bg_color(bar, lv_color_hex(0x0f172a), 0);
  lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(bar, 1, 0);
  lv_obj_set_style_border_color(bar, lv_color_hex(0x1e293b), 0);
  lv_obj_set_style_radius(bar, 0, 0);
  lv_obj_set_style_pad_hor(bar, 14, 0);
  lv_obj_set_style_pad_ver(bar, 0, 0);
  lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

  // 左侧蓝点 + 中文主标题
  lv_obj_t* dot = lv_obj_create(bar);
  lv_obj_set_size(dot, 10, 10);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, lv_color_hex(0x38bdf8), 0);
  lv_obj_set_style_border_width(dot, 0, 0);
  lv_obj_align(dot, LV_ALIGN_LEFT_MID, 0, 0);

  lv_obj_t* title = lv_label_create(bar);
  char title_buf[96];
  std::snprintf(title_buf, sizeof(title_buf), "边缘视觉质检终端  v%s",
                version_.c_str());
  lv_label_set_text(title, title_buf);
  lv_obj_set_style_text_color(title, lv_color_hex(0xf1f5f9), 0);
  lv_obj_set_style_text_font(title, &font_zh_16, 0);
  lv_obj_align(title, LV_ALIGN_LEFT_MID, 18, 0);

  // 中间配方胶囊
  lv_obj_t* recipe_pill = lv_obj_create(bar);
  lv_obj_set_size(recipe_pill, 230, 26);
  style_card(recipe_pill, 0x162238, 0x2a3f66, 13);
  lv_obj_set_style_pad_all(recipe_pill, 0, 0);
  lv_obj_clear_flag(recipe_pill, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_align(recipe_pill, LV_ALIGN_CENTER, -35, 0);

  lbl_recipe_ = lv_label_create(recipe_pill);
  lv_label_set_text(lbl_recipe_, "配方: --");
  lv_obj_set_style_text_color(lbl_recipe_, lv_color_hex(0x7dd3fc), 0);
  lv_obj_set_style_text_font(lbl_recipe_, &font_zh_14, 0);
  lv_obj_center(lbl_recipe_);

  // 右侧健康状态胶囊
  lv_obj_t* health_pill = lv_obj_create(bar);
  lv_obj_set_size(health_pill, 310, 26);
  style_card(health_pill, 0x102221, 0x1f4e45, 13);
  lv_obj_set_style_pad_all(health_pill, 0, 0);
  lv_obj_clear_flag(health_pill, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_align(health_pill, LV_ALIGN_RIGHT_MID, 0, 0);

  lbl_health_ = lv_label_create(health_pill);
  lv_label_set_text(lbl_health_, "磁盘 --% | 网络 -- | 看门狗 --");
  lv_obj_set_style_text_color(lbl_health_, lv_color_hex(0x6ee7b7), 0);
  lv_obj_set_style_text_font(lbl_health_, &font_zh_14, 0);
  lv_obj_center(lbl_health_);
}

void LvglApp::build_main_tab(lv_obj_t* tab) {
  lv_obj_set_style_pad_all(tab, 6, 0);
  lv_obj_clear_flag(tab, LV_OBJ_FLAG_SCROLLABLE);

  // 左侧 640x468 实时视频/结果画布卡片（1:1 零缩放）
  lv_obj_t* frame_box = lv_obj_create(tab);
  lv_obj_set_pos(frame_box, 0, 0);
  lv_obj_set_size(frame_box, kCanvasW + 4, kCanvasH + 4);
  style_card(frame_box, 0x020617, 0x1e3a5f, 8);
  lv_obj_set_style_border_width(frame_box, 2, 0);
  lv_obj_set_style_pad_all(frame_box, 0, 0);
  lv_obj_clear_flag(frame_box, LV_OBJ_FLAG_SCROLLABLE);

  img_preview_ = lv_img_create(frame_box);
  lv_img_set_src(img_preview_, &canvas_dsc_);
  lv_obj_center(img_preview_);

  // 画布右上角半透明 FPS 实时角标
  lv_obj_t* fps_box = lv_obj_create(frame_box);
  lv_obj_set_size(fps_box, 108, 24);
  lv_obj_set_style_bg_color(fps_box, lv_color_hex(0x090e1a), 0);
  lv_obj_set_style_bg_opa(fps_box, LV_OPA_70, 0);
  lv_obj_set_style_border_color(fps_box, lv_color_hex(0x38bdf8), 0);
  lv_obj_set_style_border_width(fps_box, 1, 0);
  lv_obj_set_style_radius(fps_box, 12, 0);
  lv_obj_set_style_pad_all(fps_box, 0, 0);
  lv_obj_clear_flag(fps_box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_align(fps_box, LV_ALIGN_TOP_RIGHT, -8, 8);

  lbl_fps_pill_ = lv_label_create(fps_box);
  lv_label_set_text(lbl_fps_pill_, "帧率 -- FPS");
  lv_obj_set_style_text_color(lbl_fps_pill_, lv_color_hex(0x7dd3fc), 0);
  lv_obj_set_style_text_font(lbl_fps_pill_, &font_zh_14, 0);
  lv_obj_center(lbl_fps_pill_);

  // 右侧控制面板 (x=652, w=360, h=472)
  const int panel_x = kCanvasW + 12;
  const int panel_w = width_ - panel_x - 12;
  lv_obj_t* panel = lv_obj_create(tab);
  lv_obj_set_pos(panel, panel_x, 0);
  lv_obj_set_size(panel, panel_w, kCanvasH + 4);
  style_card(panel, 0x0f172a, 0x1e2d4a, 10);
  lv_obj_set_style_pad_all(panel, 10, 0);
  lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(panel, 8, 0);
  lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

  // 1. 判定结果大横幅
  pnl_badge_ = lv_obj_create(panel);
  lv_obj_set_size(pnl_badge_, LV_PCT(100), 62);
  style_card(pnl_badge_, 0x162238, 0x334155, 10);
  lv_obj_set_style_border_width(pnl_badge_, 2, 0);
  lv_obj_set_style_pad_all(pnl_badge_, 0, 0);
  lv_obj_clear_flag(pnl_badge_, LV_OBJ_FLAG_SCROLLABLE);

  lbl_badge_ = lv_label_create(pnl_badge_);
  lv_label_set_text(lbl_badge_, "待机就绪");
  lv_obj_set_style_text_font(lbl_badge_, &font_zh_22, 0);
  lv_obj_set_style_text_color(lbl_badge_, lv_color_hex(0xe2e8f0), 0);
  lv_obj_center(lbl_badge_);

  // 2. 良率 KPI 三联卡片 + 进度条
  lv_obj_t* kpi_card = lv_obj_create(panel);
  lv_obj_set_size(kpi_card, LV_PCT(100), 92);
  style_card(kpi_card, 0x131d33, 0x223354, 8);
  lv_obj_set_style_pad_all(kpi_card, 8, 0);
  lv_obj_set_flex_flow(kpi_card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(kpi_card, 6, 0);
  lv_obj_clear_flag(kpi_card, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* kpi_row = lv_obj_create(kpi_card);
  lv_obj_set_size(kpi_row, LV_PCT(100), 48);
  lv_obj_set_style_bg_opa(kpi_row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(kpi_row, 0, 0);
  lv_obj_set_style_pad_all(kpi_row, 0, 0);
  lv_obj_set_flex_flow(kpi_row, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(kpi_row, 6, 0);
  lv_obj_clear_flag(kpi_row, LV_OBJ_FLAG_SCROLLABLE);

  auto make_kpi = [&](const char* title_txt, uint32_t val_col) -> lv_obj_t* {
    lv_obj_t* box = lv_obj_create(kpi_row);
    lv_obj_set_height(box, 48);
    lv_obj_set_flex_grow(box, 1);
    style_card(box, 0x0c1322, 0x1e293b, 6);
    lv_obj_set_style_pad_all(box, 2, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* lt = lv_label_create(box);
    lv_label_set_text(lt, title_txt);
    lv_obj_set_style_text_font(lt, &font_zh_14, 0);
    lv_obj_set_style_text_color(lt, lv_color_hex(0x94a3b8), 0);
    lv_obj_align(lt, LV_ALIGN_TOP_MID, 0, 2);

    lv_obj_t* lv = lv_label_create(box);
    lv_label_set_text(lv, "0");
    lv_obj_set_style_text_font(lv, &font_zh_16, 0);
    lv_obj_set_style_text_color(lv, lv_color_hex(val_col), 0);
    lv_obj_align(lv, LV_ALIGN_BOTTOM_MID, 0, -2);
    return lv;
  };
  lbl_kpi_total_ = make_kpi("总计", 0xf8fafc);
  lbl_kpi_ok_ = make_kpi("良品", 0x34d399);
  lbl_kpi_ng_ = make_kpi("不良", 0xf87171);

  lv_obj_t* bar_row = lv_obj_create(kpi_card);
  lv_obj_set_size(bar_row, LV_PCT(100), 20);
  lv_obj_set_style_bg_opa(bar_row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(bar_row, 0, 0);
  lv_obj_set_style_pad_all(bar_row, 0, 0);
  lv_obj_clear_flag(bar_row, LV_OBJ_FLAG_SCROLLABLE);

  bar_yield_ = lv_bar_create(bar_row);
  lv_obj_set_size(bar_yield_, 210, 10);
  lv_bar_set_range(bar_yield_, 0, 100);
  lv_bar_set_value(bar_yield_, 0, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(bar_yield_, lv_color_hex(0x1e293b), LV_PART_MAIN);
  lv_obj_set_style_bg_color(bar_yield_, lv_color_hex(0x10b981), LV_PART_INDICATOR);
  lv_obj_set_style_radius(bar_yield_, 5, LV_PART_MAIN);
  lv_obj_set_style_radius(bar_yield_, 5, LV_PART_INDICATOR);
  lv_obj_align(bar_yield_, LV_ALIGN_LEFT_MID, 0, 0);

  lbl_yield_pct_ = lv_label_create(bar_row);
  lv_label_set_text(lbl_yield_pct_, "良率 --%");
  lv_obj_set_style_text_font(lbl_yield_pct_, &font_zh_14, 0);
  lv_obj_set_style_text_color(lbl_yield_pct_, lv_color_hex(0xcbd5e1), 0);
  lv_obj_align(lbl_yield_pct_, LV_ALIGN_RIGHT_MID, 0, 0);

  // 3. 工单号输入行
  lv_obj_t* wo_row = lv_obj_create(panel);
  lv_obj_set_size(wo_row, LV_PCT(100), 40);
  lv_obj_set_style_bg_opa(wo_row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(wo_row, 0, 0);
  lv_obj_set_style_pad_all(wo_row, 0, 0);
  lv_obj_set_flex_flow(wo_row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(wo_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(wo_row, 8, 0);
  lv_obj_clear_flag(wo_row, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* wo_lbl = lv_label_create(wo_row);
  lv_label_set_text(wo_lbl, "工单号");
  lv_obj_set_style_text_font(wo_lbl, &font_zh_14, 0);
  lv_obj_set_style_text_color(wo_lbl, lv_color_hex(0x94a3b8), 0);

  ta_work_order_ = lv_textarea_create(wo_row);
  lv_obj_set_height(ta_work_order_, 36);
  lv_obj_set_flex_grow(ta_work_order_, 1);
  lv_textarea_set_one_line(ta_work_order_, true);
  lv_textarea_set_text(ta_work_order_, "WO-2026-001");
  lv_obj_set_style_bg_color(ta_work_order_, lv_color_hex(0x0b1222), 0);
  lv_obj_set_style_border_color(ta_work_order_, lv_color_hex(0x2a3f66), 0);
  lv_obj_set_style_text_color(ta_work_order_, lv_color_hex(0xf1f5f9), 0);
  lv_obj_set_style_text_font(ta_work_order_, &font_zh_14, 0);
  lv_obj_set_style_radius(ta_work_order_, 6, 0);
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

  // 4. 主触发大按钮
  lv_obj_t* btn_run = lv_btn_create(panel);
  lv_obj_set_size(btn_run, LV_PCT(100), 48);
  lv_obj_set_style_bg_color(btn_run, lv_color_hex(0x2563eb), 0);
  lv_obj_set_style_bg_color(btn_run, lv_color_hex(0x1d4ed8), LV_STATE_PRESSED);
  lv_obj_set_style_radius(btn_run, 8, 0);
  lv_obj_set_style_shadow_width(btn_run, 10, 0);
  lv_obj_set_style_shadow_color(btn_run, lv_color_hex(0x1d4ed8), 0);
  lv_obj_set_style_shadow_opa(btn_run, LV_OPA_40, 0);
  lv_obj_t* lbl_run = lv_label_create(btn_run);
  lv_label_set_text(lbl_run, "立即单次检测");
  lv_obj_set_style_text_font(lbl_run, &font_zh_16, 0);
  lv_obj_set_style_text_color(lbl_run, lv_color_hex(0xffffff), 0);
  lv_obj_center(lbl_run);
  lv_obj_add_event_cb(
      btn_run,
      [](lv_event_t* e) {
        auto* self = static_cast<LvglApp*>(lv_event_get_user_data(e));
        if (self->cbs_.on_run_once) {
          const char* wo = lv_textarea_get_text(self->ta_work_order_);
          self->cbs_.on_run_once("op1", wo ? wo : "WO-001");
        }
      },
      LV_EVENT_CLICKED, this);

  // 5. 2x2 功能按钮网格
  auto make_grid_row = [&]() -> lv_obj_t* {
    lv_obj_t* r = lv_obj_create(panel);
    lv_obj_set_size(r, LV_PCT(100), 46);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_pad_all(r, 0, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(r, 8, 0);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    return r;
  };

  auto add_grid_btn = [&](lv_obj_t* row, const char* txt, uint32_t bg_hex,
                          lv_event_cb_t cb, lv_obj_t** out_btn = nullptr) -> lv_obj_t* {
    lv_obj_t* b = lv_btn_create(row);
    lv_obj_set_height(b, 46);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_style_bg_color(b, lv_color_hex(bg_hex), 0);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, lv_color_hex(0x334155), 0);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, &font_zh_14, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(0xf8fafc), 0);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
    if (out_btn) *out_btn = b;
    return l;
  };

  lv_obj_t* row1 = make_grid_row();
  lbl_cont_btn_ = add_grid_btn(
      row1, "连续检测: 关", 0x1e293b,
      [](lv_event_t* e) {
        auto* self = static_cast<LvglApp*>(lv_event_get_user_data(e));
        self->continuous_on_ = !self->continuous_on_;
        lv_label_set_text(self->lbl_cont_btn_,
                          self->continuous_on_ ? "连续检测: 开" : "连续检测: 关");
        if (self->btn_cont_) {
          lv_obj_set_style_bg_color(
              self->btn_cont_,
              lv_color_hex(self->continuous_on_ ? 0x059669 : 0x1e293b), 0);
        }
        if (self->cbs_.on_toggle_continuous) {
          self->cbs_.on_toggle_continuous(self->continuous_on_);
        }
      },
      &btn_cont_);

  lbl_src_btn_ = add_grid_btn(row1, "输入源: 相机", 0x0f766e, [](lv_event_t* e) {
    auto* self = static_cast<LvglApp*>(lv_event_get_user_data(e));
    if (self->cbs_.on_toggle_source) self->cbs_.on_toggle_source();
  });

  lv_obj_t* row2 = make_grid_row();
  add_grid_btn(row2, "告警消音", 0xb45309, [](lv_event_t* e) {
    auto* self = static_cast<LvglApp*>(lv_event_get_user_data(e));
    if (self->cbs_.on_silence_alarm) self->cbs_.on_silence_alarm();
    self->push_toast("已执行告警消音");
  });

  add_grid_btn(row2, "检查升级", 0x4338ca, [](lv_event_t* e) {
    auto* self = static_cast<LvglApp*>(lv_event_get_user_data(e));
    if (self->cbs_.on_check_ota) {
      self->push_toast(self->cbs_.on_check_ota());
    }
  });

  // 6. 快捷操作提示卡片
  lv_obj_t* tip_card = lv_obj_create(panel);
  lv_obj_set_size(tip_card, LV_PCT(100), 66);
  style_card(tip_card, 0x0c1322, 0x1e293b, 8);
  lv_obj_set_style_pad_all(tip_card, 8, 0);
  lv_obj_clear_flag(tip_card, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* tip = lv_label_create(tip_card);
  lv_label_set_text(tip, "快捷触发: 按板载实体按键 KEY0\n"
                         "远程运维: http://板卡IP:8080/api/status");
  lv_obj_set_style_text_font(tip, &font_zh_14, 0);
  lv_obj_set_style_text_color(tip, lv_color_hex(0x64748b), 0);
  lv_obj_align(tip, LV_ALIGN_LEFT_MID, 2, 0);
}

void LvglApp::build_details_tab(lv_obj_t* tab) {
  lv_obj_set_style_pad_all(tab, 10, 0);
  tbl_details_ = lv_table_create(tab);
  lv_obj_set_size(tbl_details_, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_text_font(tbl_details_, &font_zh_14, 0);
  lv_obj_set_style_bg_color(tbl_details_, lv_color_hex(0x0f172a), LV_PART_ITEMS);
  lv_obj_set_style_border_color(tbl_details_, lv_color_hex(0x1e293b), LV_PART_ITEMS);
  lv_table_set_col_cnt(tbl_details_, 4);
  lv_table_set_col_width(tbl_details_, 0, 210);
  lv_table_set_col_width(tbl_details_, 1, 150);
  lv_table_set_col_width(tbl_details_, 2, 110);
  lv_table_set_col_width(tbl_details_, 3, 520);
  lv_table_set_cell_value(tbl_details_, 0, 0, "检测项");
  lv_table_set_cell_value(tbl_details_, 0, 1, "规则类型");
  lv_table_set_cell_value(tbl_details_, 0, 2, "判定");
  lv_table_set_cell_value(tbl_details_, 0, 3, "实测详情");
}

void LvglApp::build_history_tab(lv_obj_t* tab) {
  lv_obj_set_style_pad_all(tab, 10, 0);
  lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(tab, 8, 0);

  lv_obj_t* row = lv_obj_create(tab);
  lv_obj_set_size(row, LV_PCT(100), 44);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(row, 10, 0);
  lv_obj_set_style_pad_all(row, 2, 0);
  lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(row, 0, 0);

  auto add_hbtn = [&](const char* label, uint32_t col, lv_event_cb_t cb) {
    lv_obj_t* b = lv_btn_create(row);
    lv_obj_set_size(b, 140, 36);
    lv_obj_set_style_bg_color(b, lv_color_hex(col), 0);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_t* l = lv_label_create(b);
    lv_label_set_text(l, label);
    lv_obj_set_style_text_font(l, &font_zh_14, 0);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
  };
  add_hbtn("全部记录", 0x2563eb, [](lv_event_t* e) {
    auto* s = static_cast<LvglApp*>(lv_event_get_user_data(e));
    s->refresh_history_table(-1);
  });
  add_hbtn("仅看良品", 0x059669, [](lv_event_t* e) {
    auto* s = static_cast<LvglApp*>(lv_event_get_user_data(e));
    s->refresh_history_table(1);
  });
  add_hbtn("仅看不良", 0xdc2626, [](lv_event_t* e) {
    auto* s = static_cast<LvglApp*>(lv_event_get_user_data(e));
    s->refresh_history_table(0);
  });
  add_hbtn("导出 CSV 报表", 0x0f766e, [](lv_event_t* e) {
    auto* s = static_cast<LvglApp*>(lv_event_get_user_data(e));
    if (s->cbs_.on_export_csv) s->push_toast(s->cbs_.on_export_csv());
  });

  tbl_history_ = lv_table_create(tab);
  lv_obj_set_size(tbl_history_, LV_PCT(100), 406);
  lv_obj_set_style_text_font(tbl_history_, &font_zh_14, 0);
  lv_obj_set_style_bg_color(tbl_history_, lv_color_hex(0x0f172a), LV_PART_ITEMS);
  lv_obj_set_style_border_color(tbl_history_, lv_color_hex(0x1e293b), LV_PART_ITEMS);
  lv_table_set_col_cnt(tbl_history_, 5);
  lv_table_set_col_width(tbl_history_, 0, 70);
  lv_table_set_col_width(tbl_history_, 1, 190);
  lv_table_set_col_width(tbl_history_, 2, 100);
  lv_table_set_col_width(tbl_history_, 3, 100);
  lv_table_set_col_width(tbl_history_, 4, 520);
  lv_table_set_cell_value(tbl_history_, 0, 0, "编号");
  lv_table_set_cell_value(tbl_history_, 0, 1, "检测时间");
  lv_table_set_cell_value(tbl_history_, 0, 2, "判定");
  lv_table_set_cell_value(tbl_history_, 0, 3, "耗时(ms)");
  lv_table_set_cell_value(tbl_history_, 0, 4, "不良原因");
}

void LvglApp::build_system_tab(lv_obj_t* tab) {
  lv_obj_set_style_pad_all(tab, 12, 0);
  lv_obj_set_flex_flow(tab, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(tab, 10, 0);

  lv_obj_t* info_card = lv_obj_create(tab);
  lv_obj_set_size(info_card, LV_PCT(100), 64);
  style_card(info_card, 0x11192c, 0x223354, 8);
  lv_obj_set_style_pad_all(info_card, 12, 0);
  lv_obj_clear_flag(info_card, LV_OBJ_FLAG_SCROLLABLE);

  lbl_sys_info_ = lv_label_create(info_card);
  lv_label_set_text(lbl_sys_info_, "系统状态: 正在初始化...");
  lv_obj_set_style_text_font(lbl_sys_info_, &font_zh_16, 0);
  lv_obj_set_style_text_color(lbl_sys_info_, lv_color_hex(0x38bdf8), 0);
  lv_obj_align(lbl_sys_info_, LV_ALIGN_LEFT_MID, 0, 0);

  lv_obj_t* log_card = lv_obj_create(tab);
  lv_obj_set_size(log_card, LV_PCT(100), 382);
  style_card(log_card, 0x0b1222, 0x1e2d4a, 8);
  lv_obj_set_style_pad_all(log_card, 10, 0);

  lbl_logs_ = lv_label_create(log_card);
  lv_obj_set_width(lbl_logs_, LV_PCT(100));
  lv_label_set_text(lbl_logs_, "暂无运行日志...");
  lv_obj_set_style_text_font(lbl_logs_, &font_zh_14, 0);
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
    lv_table_set_cell_value(tbl_history_, i + 1, 2, r.pass ? "合格 OK" : "不良 NG");
    lv_table_set_cell_value(tbl_history_, i + 1, 3, ms_s);
    lv_table_set_cell_value(tbl_history_, i + 1, 4,
                            r.failure_reason.empty() ? "-" : r.failure_reason.c_str());
  }
}

void LvglApp::update_canvas_pixels(const cv::Mat& bgr) {
  if (bgr.empty() || !img_preview_) return;

  // 若源图正好宽=640 且高>=468（如 640x480 UVC 相机），直接零缩放居中裁剪，节省单核 ARM 缩放开销
  cv::Mat src_view;
  if (bgr.cols == kCanvasW && bgr.rows == kCanvasH) {
    src_view = bgr;
  } else if (bgr.cols == kCanvasW && bgr.rows > kCanvasH) {
    const int y0 = (bgr.rows - kCanvasH) / 2;
    src_view = bgr(cv::Rect(0, y0, kCanvasW, kCanvasH));
  } else {
    cv::resize(bgr, src_view, cv::Size(kCanvasW, kCanvasH), 0, 0, cv::INTER_NEAREST);
  }

#if LV_COLOR_DEPTH == 16
  // 直接输出 16-bit RGB565 到 canvas_buf_（OpenCV NEON 加速，零额外 memcpy）
  cv::Mat dst565(kCanvasH, kCanvasW, CV_8UC2, canvas_buf_.data());
  if (src_view.channels() == 1) {
    cv::Mat bgr3;
    cv::cvtColor(src_view, bgr3, cv::COLOR_GRAY2BGR);
    cv::cvtColor(bgr3, dst565, cv::COLOR_BGR2BGR565);
  } else {
    cv::cvtColor(src_view, dst565, cv::COLOR_BGR2BGR565);
  }
#else
  cv::Mat dst32(kCanvasH, kCanvasW, CV_8UC4, canvas_buf_.data());
  if (src_view.channels() == 1) {
    cv::cvtColor(src_view, dst32, cv::COLOR_GRAY2BGRA);
  } else {
    cv::cvtColor(src_view, dst32, cv::COLOR_BGR2BGRA);
  }
#endif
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

void LvglApp::push_yield_snapshot(const YieldSummary& yield, bool refresh_history) {
  std::lock_guard<std::mutex> lock(mu_);
  pending_yield_only_ = yield;
  has_pending_yield_only_ = true;
  if (refresh_history) pending_refresh_history_ = true;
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
  bool got_yield_only = false;
  YieldSummary yield_only;
  bool do_refresh_history = false;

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
    if (has_pending_yield_only_) {
      yield_only = pending_yield_only_;
      has_pending_yield_only_ = false;
      got_yield_only = true;
    }
    if (pending_refresh_history_) {
      do_refresh_history = true;
      pending_refresh_history_ = false;
    }
    if (!pending_toast_.empty()) {
      toast = std::move(pending_toast_);
      pending_toast_.clear();
    }
  }

  auto apply_yield_widgets = [&](const YieldSummary& y) {
    if (lbl_kpi_total_) {
      char b[32];
      std::snprintf(b, sizeof(b), "%lld", static_cast<long long>(y.total));
      lv_label_set_text(lbl_kpi_total_, b);
    }
    if (lbl_kpi_ok_) {
      char b[32];
      std::snprintf(b, sizeof(b), "%lld", static_cast<long long>(y.ok));
      lv_label_set_text(lbl_kpi_ok_, b);
    }
    if (lbl_kpi_ng_) {
      char b[32];
      std::snprintf(b, sizeof(b), "%lld", static_cast<long long>(y.ng));
      lv_label_set_text(lbl_kpi_ng_, b);
    }
    if (bar_yield_) {
      int pct_i = static_cast<int>(y.yield_pct + 0.5);
      if (pct_i < 0) pct_i = 0;
      if (pct_i > 100) pct_i = 100;
      lv_bar_set_value(bar_yield_, pct_i, LV_ANIM_OFF);
    }
    if (lbl_yield_pct_) {
      char b[48];
      if (y.total > 0) {
        std::snprintf(b, sizeof(b), "良率 %.1f%%", y.yield_pct);
      } else {
        std::snprintf(b, sizeof(b), "良率 --%%");
      }
      lv_label_set_text(lbl_yield_pct_, b);
    }
  };

  if (got_recipe && lbl_recipe_) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "配方: %s v%s", prod.c_str(), ver.c_str());
    lv_label_set_text(lbl_recipe_, buf);
  }
  if (got_yield_only && !got_res) {
    apply_yield_widgets(yield_only);
  }
  if (do_refresh_history && !got_res) {
    refresh_history_table(history_filter_);
  }

  if (got_res) {
    rendered_results_.fetch_add(1, std::memory_order_relaxed);
    freeze_until_ms_ = now_ms() + 1200;
    if (!res.annotated_bgr.empty()) update_canvas_pixels(res.annotated_bgr);

    const uint32_t border_col = res.pass ? 0x10b981 : 0xef4444;
    const uint32_t bg_col = res.pass ? 0x064e3b : 0x450a0a;
    const uint32_t txt_col = res.pass ? 0x6ee7b7 : 0xfca5a5;
    if (pnl_badge_) {
      lv_obj_set_style_bg_color(pnl_badge_, lv_color_hex(bg_col), 0);
      lv_obj_set_style_border_color(pnl_badge_, lv_color_hex(border_col), 0);
    }
    if (lbl_badge_) {
      char badge_buf[64];
      std::snprintf(badge_buf, sizeof(badge_buf), "%s  %.1f ms",
                    res.pass ? "合格 [OK]" : "不良 [NG]", res.infer_ms);
      lv_label_set_text(lbl_badge_, badge_buf);
      lv_obj_set_style_text_color(lbl_badge_, lv_color_hex(txt_col), 0);
    }

    apply_yield_widgets(yield);

    if (tbl_details_) {
      lv_table_set_row_cnt(tbl_details_, static_cast<uint16_t>(res.items.size() + 1));
      for (size_t i = 0; i < res.items.size(); ++i) {
        const auto& it = res.items[i];
        lv_table_set_cell_value(tbl_details_, static_cast<uint16_t>(i + 1), 0,
                                it.name.c_str());
        lv_table_set_cell_value(tbl_details_, static_cast<uint16_t>(i + 1), 1,
                                rule_type_zh(it.type));
        lv_table_set_cell_value(tbl_details_, static_cast<uint16_t>(i + 1), 2,
                                it.pass ? "通过" : "未通过");
        lv_table_set_cell_value(tbl_details_, static_cast<uint16_t>(i + 1), 3,
                                it.detail.c_str());
      }
    }

    if (lbl_footer_) {
      char foot_buf[192];
      std::snprintf(foot_buf, sizeof(foot_buf),
                    "最近判定: %s (%.1f ms) | 平均 %.1f ms | 运维 :8080 | 落盘队列: %lu",
                    res.pass ? "合格" : "不良", res.infer_ms, lat.avg_ms,
                    static_cast<unsigned long>(persist_depth));
      lv_label_set_text(lbl_footer_, foot_buf);
    }
    refresh_history_table(history_filter_);
  } else if (got_frame && now_ms() >= freeze_until_ms_) {
    // 仅在“实时检测”页签激活时刷新视频画布，切换其他页签时零视频绘制开销
    if (!tabview_ || lv_tabview_get_tab_act(tabview_) == 0) {
      update_canvas_pixels(frame);
      const uint64_t now = now_ms();
      if (fps_window_start_ms_ == 0) fps_window_start_ms_ = now;
      ++fps_window_frames_;
      if (now - fps_window_start_ms_ >= 1000) {
        const double fps = static_cast<double>(fps_window_frames_) * 1000.0 /
                           static_cast<double>(now - fps_window_start_ms_);
        preview_fps_.store(fps, std::memory_order_relaxed);
        fps_window_start_ms_ = now;
        fps_window_frames_ = 0;
        if (lbl_fps_pill_) {
          char fbuf[32];
          std::snprintf(fbuf, sizeof(fbuf), "帧率 %.1f FPS", fps);
          lv_label_set_text(lbl_fps_pill_, fbuf);
        }
      }
    }
  }

  if (got_health) {
    if (lbl_health_) {
      char hbuf[96];
      std::snprintf(hbuf, sizeof(hbuf), "磁盘 %d%% | 网络 %s | 看门狗 %s",
                    health.disk_usage_pct, health.network_ok ? "在线" : "离线",
                    health.all_threads_alive ? "正常" : "异常");
      lv_label_set_text(lbl_health_, hbuf);
      lv_obj_set_style_text_color(
          lbl_health_,
          lv_color_hex(health.all_threads_alive ? 0x6ee7b7 : 0xfca5a5), 0);
    }
    if (lbl_src_btn_) {
      char sbuf[64];
      std::snprintf(sbuf, sizeof(sbuf), "输入源: %s", src_name.c_str());
      lv_label_set_text(lbl_src_btn_, sbuf);
    }
    if (lbl_sys_info_) {
      char sinfo[256];
      std::snprintf(
          sinfo, sizeof(sinfo),
          "版本 v%s | 实时帧率 %.1f FPS | 磁盘 %d%% | 喂狗 %llu 次 | 网络 %s | 输入源 %s",
          version_.c_str(), preview_fps_.load(std::memory_order_relaxed),
          health.disk_usage_pct,
          static_cast<unsigned long long>(health.feed_count),
          health.network_ok ? "在线" : "离线", src_name.c_str());
      lv_label_set_text(lbl_sys_info_, sinfo);
    }
    if (lbl_logs_) {
      const auto recent = Logger::instance().recent_lines(14);
      std::string joined;
      for (const auto& line : recent) {
        joined += line;
        joined += "\n";
      }
      if (!joined.empty()) lv_label_set_text(lbl_logs_, joined.c_str());
    }
  }

  if (!toast.empty() && lbl_footer_) {
    lv_label_set_text(lbl_footer_, toast.c_str());
  }
}

}  // namespace evi
