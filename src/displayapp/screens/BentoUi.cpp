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

  void SetPillState(lv_obj_t* btn, lv_obj_t* lbl, bool active, lv_color_t accent, lv_color_t accentBg, lv_coord_t radius) {
    StyleButton(btn, active ? accentBg : kSurface, active ? accent : kBorder, 1, radius);
    if (lbl != nullptr) {
      lv_obj_set_style_local_text_color(lbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, active ? accent : kMuted);
    }
  }

  lv_obj_t* MakeToggle(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h, lv_obj_t** knobOut) {
    lv_obj_t* track = MakeCard(parent, x, y, w, h, static_cast<lv_coord_t>(h / 2), kSurface2, kBorder, 1);
    const lv_coord_t ks = static_cast<lv_coord_t>(h - 6);
    lv_obj_t* knob = MakeCard(track, 3, 3, ks, ks, static_cast<lv_coord_t>(ks / 2), kMuted, kMuted, 0);
    if (knobOut != nullptr) {
      *knobOut = knob;
    }
    return track;
  }

  void SetToggleState(lv_obj_t* track, lv_obj_t* knob, bool on, lv_color_t onColor) {
    const lv_coord_t w = lv_obj_get_width(track);
    const lv_coord_t h = lv_obj_get_height(track);
    StyleCard(track, on ? onColor : kSurface2, on ? onColor : kBorder, 1, static_cast<lv_coord_t>(h / 2));
    if (knob != nullptr) {
      const lv_coord_t ks = static_cast<lv_coord_t>(h - 6);
      lv_obj_set_pos(knob, on ? static_cast<lv_coord_t>(w - 3 - ks) : 3, 3);
      StyleCard(knob, on ? kScreenBg : kMuted, kMuted, 0, static_cast<lv_coord_t>(ks / 2));
    }
  }

  void MakeHeader(const char* title, lv_color_t color, const char* tag) {
    lv_obj_t* lbl = MakeLabel(lv_scr_act(), title, color, &jetbrains_mono_bold_20, true);
    lv_obj_set_pos(lbl, 12, 8);
    if (tag != nullptr && tag[0] != '\0') {
      lv_obj_t* t = MakeLabel(lv_scr_act(), tag, kMuted, &jetbrains_mono_14, true);
      lv_obj_align(t, lv_scr_act(), LV_ALIGN_IN_TOP_RIGHT, -12, 11);
    }
  }
}
