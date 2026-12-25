#include "displayapp/screens/BentoUi.h"

namespace Pinetime::Applications::Screens::BentoUi {
  void SetScreenBg(lv_obj_t* scr) {
    if (scr == nullptr) {
      scr = lv_scr_act();
    }
    lv_obj_set_style_local_bg_color(scr, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, kScreenBg);
    lv_obj_set_style_local_bg_opa(scr, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, LV_OPA_COVER);
  }

  void StyleCard(lv_obj_t* obj, lv_color_t bg, lv_color_t border, uint8_t borderW, lv_coord_t radius) {
    lv_obj_set_style_local_radius(obj, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, radius);
    lv_obj_set_style_local_bg_color(obj, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, bg);
    lv_obj_set_style_local_bg_opa(obj, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, LV_OPA_COVER);
    lv_obj_set_style_local_border_color(obj, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, border);
    lv_obj_set_style_local_border_width(obj, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, borderW);
    lv_obj_set_style_local_pad_all(obj, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 0);
  }

  void StyleButton(lv_obj_t* btn, lv_color_t bg, lv_color_t border, uint8_t borderW, lv_coord_t radius) {
    lv_obj_set_style_local_radius(btn, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, radius);
    lv_obj_set_style_local_bg_color(btn, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, bg);
    lv_obj_set_style_local_bg_opa(btn, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, LV_OPA_COVER);
    lv_obj_set_style_local_bg_color(btn, LV_BTN_PART_MAIN, LV_STATE_PRESSED, kPressed);
    lv_obj_set_style_local_border_color(btn, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, border);
    lv_obj_set_style_local_border_width(btn, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, borderW);
    lv_obj_set_style_local_pad_all(btn, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, 0);
  }

  void StyleArc(lv_obj_t* arc, lv_color_t track, lv_color_t indic, uint8_t width) {
    lv_obj_set_style_local_line_color(arc, LV_ARC_PART_BG, LV_STATE_DEFAULT, track);
    lv_obj_set_style_local_line_color(arc, LV_ARC_PART_INDIC, LV_STATE_DEFAULT, indic);
    lv_obj_set_style_local_line_width(arc, LV_ARC_PART_BG, LV_STATE_DEFAULT, width);
    lv_obj_set_style_local_line_width(arc, LV_ARC_PART_INDIC, LV_STATE_DEFAULT, width);
    lv_obj_set_style_local_bg_opa(arc, LV_ARC_PART_BG, LV_STATE_DEFAULT, LV_OPA_TRANSP);
    lv_obj_set_style_local_border_width(arc, LV_ARC_PART_BG, LV_STATE_DEFAULT, 0);
  }

  void StyleBar(lv_obj_t* bar, lv_color_t bg, lv_color_t indic, lv_coord_t radius) {
    lv_obj_set_style_local_bg_color(bar, LV_BAR_PART_BG, LV_STATE_DEFAULT, bg);
    lv_obj_set_style_local_bg_color(bar, LV_BAR_PART_INDIC, LV_STATE_DEFAULT, indic);
    lv_obj_set_style_local_radius(bar, LV_BAR_PART_BG, LV_STATE_DEFAULT, radius);
    lv_obj_set_style_local_radius(bar, LV_BAR_PART_INDIC, LV_STATE_DEFAULT, radius);
  }

  lv_obj_t* MakeCard(lv_obj_t* parent,
                     lv_coord_t x,
                     lv_coord_t y,
                     lv_coord_t w,
                     lv_coord_t h,
                     lv_coord_t radius,
                     lv_color_t bg,
                     lv_color_t border,
                     uint8_t borderW) {
    lv_obj_t* obj = lv_obj_create(parent, nullptr);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    StyleCard(obj, bg, border, borderW, radius);
    lv_obj_set_click(obj, false);
    return obj;
  }

  lv_obj_t* MakeLabel(lv_obj_t* parent, const char* text, lv_color_t color, const lv_font_t* font, bool isStatic) {
    lv_obj_t* lbl = lv_label_create(parent, nullptr);
    if (text != nullptr) {
      if (isStatic) {
        lv_label_set_text_static(lbl, text);
      } else {
        lv_label_set_text(lbl, text);
      }
    }
    lv_obj_set_style_local_text_color(lbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, color);
    if (font != nullptr) {
      lv_obj_set_style_local_text_font(lbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, font);
    }
    return lbl;
  }

  lv_obj_t* MakeButton(lv_obj_t* parent,
                       lv_coord_t x,
                       lv_coord_t y,
                       lv_coord_t w,
                       lv_coord_t h,
                       lv_coord_t radius,
                       lv_color_t bg,
                       lv_color_t border,
                       uint8_t borderW,
                       void* userData,
                       lv_event_cb_t cb) {
    lv_obj_t* btn = lv_btn_create(parent, nullptr);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    StyleButton(btn, bg, border, borderW, radius);
    lv_obj_set_user_data(btn, userData);
    if (cb != nullptr) {
      lv_obj_set_event_cb(btn, cb);
    }
    return btn;
  }

  lv_obj_t* MakeLabeledButton(lv_obj_t* parent,
                              lv_coord_t x,
                              lv_coord_t y,
                              lv_coord_t w,
                              lv_coord_t h,
                              lv_coord_t radius,
                              lv_color_t bg,
                              lv_color_t border,
                              uint8_t borderW,
                              const char* text,
                              lv_color_t textColor,
                              const lv_font_t* font,
                              void* userData,
                              lv_event_cb_t cb) {
    lv_obj_t* btn = MakeButton(parent, x, y, w, h, radius, bg, border, borderW, userData, cb);
    lv_obj_t* lbl = MakeLabel(btn, text, textColor, font, true);
    lv_obj_align(lbl, btn, LV_ALIGN_CENTER, 0, 0);
    return btn;
  }

  lv_obj_t* MakeDot(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t size, bool active, lv_color_t activeCol) {
    return MakeCard(parent, x, y, size, size, static_cast<lv_coord_t>(size / 2), active ? activeCol : kDotOff, kDotOff, 0);
  }
}
