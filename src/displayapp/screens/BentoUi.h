#pragma once

#include <lvgl/lvgl.h>
#include <cstdint>

namespace Pinetime::Applications::Screens::BentoUi {
  // Unified Bento Dark palette for PineTime (RGB565)
  inline constexpr lv_color_t kScreenBg = LV_COLOR_MAKE(0x05, 0x07, 0x0B);
  inline constexpr lv_color_t kBarBg = LV_COLOR_MAKE(0x0E, 0x12, 0x1A);
  inline constexpr lv_color_t kBarBorder = LV_COLOR_MAKE(0x28, 0x30, 0x40);
  inline constexpr lv_color_t kSurface = LV_COLOR_MAKE(0x18, 0x1D, 0x28);
  inline constexpr lv_color_t kSurface2 = LV_COLOR_MAKE(0x23, 0x2A, 0x3A);
  inline constexpr lv_color_t kPressed = LV_COLOR_MAKE(0x2F, 0x3B, 0x52);
  inline constexpr lv_color_t kBorder = LV_COLOR_MAKE(0x34, 0x3E, 0x52);
  inline constexpr lv_color_t kMuted = LV_COLOR_MAKE(0x94, 0xA0, 0xB8);
  inline constexpr lv_color_t kDotOff = LV_COLOR_MAKE(0x3C, 0x46, 0x5A);

  inline constexpr lv_color_t kAmber = LV_COLOR_MAKE(0xF5, 0xA6, 0x23);
  inline constexpr lv_color_t kAmberBg = LV_COLOR_MAKE(0x2E, 0x22, 0x12);
  inline constexpr lv_color_t kCyan = LV_COLOR_MAKE(0x38, 0xBD, 0xF8);
  inline constexpr lv_color_t kCyanBg = LV_COLOR_MAKE(0x12, 0x2A, 0x38);
  inline constexpr lv_color_t kGreen = LV_COLOR_MAKE(0x34, 0xD3, 0x99);
  inline constexpr lv_color_t kGreenBg = LV_COLOR_MAKE(0x16, 0x36, 0x2A);
  inline constexpr lv_color_t kResultBg = LV_COLOR_MAKE(0x0E, 0x14, 0x1E);
  inline constexpr lv_color_t kCoral = LV_COLOR_MAKE(0xFB, 0x71, 0x85);
  inline constexpr lv_color_t kCoralBg = LV_COLOR_MAKE(0x37, 0x1C, 0x24);
  inline constexpr lv_color_t kIndigo = LV_COLOR_MAKE(0x81, 0x8C, 0xF8);
  inline constexpr lv_color_t kIndigoBg = LV_COLOR_MAKE(0x1E, 0x21, 0x3B);

  void SetScreenBg(lv_obj_t* scr = nullptr);

  void StyleCard(lv_obj_t* obj, lv_color_t bg, lv_color_t border, uint8_t borderW = 1, lv_coord_t radius = 12);
  void StyleButton(lv_obj_t* btn, lv_color_t bg, lv_color_t border, uint8_t borderW = 1, lv_coord_t radius = 10);
  void StyleArc(lv_obj_t* arc, lv_color_t track, lv_color_t indic, uint8_t width);
  void StyleBar(lv_obj_t* bar, lv_color_t bg, lv_color_t indic, lv_coord_t radius = 6);

  lv_obj_t* MakeCard(lv_obj_t* parent,
                     lv_coord_t x,
                     lv_coord_t y,
                     lv_coord_t w,
                     lv_coord_t h,
                     lv_coord_t radius,
                     lv_color_t bg,
                     lv_color_t border,
                     uint8_t borderW = 1);

  lv_obj_t* MakeLabel(lv_obj_t* parent, const char* text, lv_color_t color, const lv_font_t* font = nullptr, bool isStatic = true);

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
                       lv_event_cb_t cb);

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
                              lv_event_cb_t cb);

  lv_obj_t* MakeDot(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t size, bool active, lv_color_t activeCol = kCyan);

  void SetPillState(lv_obj_t* btn, lv_obj_t* lbl, bool active, lv_color_t accent, lv_color_t accentBg, lv_coord_t radius = 10);
  lv_obj_t* MakeToggle(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h, lv_obj_t** knobOut);
  void SetToggleState(lv_obj_t* track, lv_obj_t* knob, bool on, lv_color_t onColor = kGreen);
  void MakeHeader(const char* title, lv_color_t color, const char* tag = nullptr);
}
