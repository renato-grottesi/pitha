#pragma once

#include <cstddef>
#include <cstdint>
#include <lvgl/lvgl.h>
#include "components/fs/FS.h"

namespace Pinetime::Applications::Screens::GameMenu {
  // Bento Dark palette shared across all games (matches AtAGlance & Yahtzee)
  constexpr lv_color_t kColorBg = LV_COLOR_MAKE(0x04, 0x05, 0x08);
  constexpr lv_color_t kColorPanel = LV_COLOR_MAKE(0x1A, 0x1D, 0x24);
  constexpr lv_color_t kColorBorder = LV_COLOR_MAKE(0x2E, 0x34, 0x40);
  constexpr lv_color_t kColorWhite = LV_COLOR_MAKE(0xF8, 0xF9, 0xFA);
  constexpr lv_color_t kColorMuted = LV_COLOR_MAKE(0x8B, 0x94, 0x9E);
  constexpr lv_color_t kColorDim = LV_COLOR_MAKE(0x45, 0x4D, 0x59);
  constexpr lv_color_t kColorCyan = LV_COLOR_MAKE(0x52, 0xD1, 0xFF);
  constexpr lv_color_t kColorAmber = LV_COLOR_MAKE(0xFF, 0xA7, 0x26);
  constexpr lv_color_t kColorGreen = LV_COLOR_MAKE(0x2E, 0xE0, 0x76);
  constexpr lv_color_t kColorGreenBg = LV_COLOR_MAKE(0x10, 0x2C, 0x1E);

  constexpr lv_area_t kAreaContinue = {14, 70, 226, 128};
  constexpr lv_area_t kAreaNewGame = {14, 140, 226, 190};
  constexpr lv_area_t kAreaBestBar = {14, 202, 226, 230};

  enum class MenuAction : uint8_t {
    None = 0,
    Continue,
    NewGame,
  };

  uint32_t Checksum(const void* data, size_t len);
  bool LoadFile(Controllers::FS& fs, const char* path, void* out, size_t size);
  void SaveFile(Controllers::FS& fs, const char* path, const void* data, size_t size);

  bool PointInArea(const lv_area_t& a, lv_coord_t x, lv_coord_t y);
  void DrawFilledRect(const lv_area_t& area,
                      const lv_area_t* clipArea,
                      lv_color_t bgColor,
                      lv_coord_t radius,
                      lv_coord_t borderWidth = 0,
                      lv_color_t borderColor = LV_COLOR_BLACK);
  void DrawOutlineRect(const lv_area_t& area,
                       const lv_area_t* clipArea,
                       lv_color_t borderColor,
                       lv_coord_t radius,
                       lv_coord_t borderWidth);
  void DrawTextCenter(const lv_area_t& box,
                      const lv_area_t* clipArea,
                      const lv_font_t* font,
                      lv_color_t color,
                      const char* txt);
  lv_coord_t MeasureText(const char* txt, const lv_font_t* font);
  void DrawTextLeft(lv_coord_t x,
                    lv_coord_t y1,
                    lv_coord_t y2,
                    const lv_area_t* clipArea,
                    const lv_font_t* font,
                    lv_color_t color,
                    const char* txt);
  void DrawTextRight(lv_coord_t rx,
                     lv_coord_t y1,
                     lv_coord_t y2,
                     const lv_area_t* clipArea,
                     const lv_font_t* font,
                     lv_color_t color,
                     const char* txt);
  void DrawPillBox(const lv_area_t& box,
                   const lv_area_t* clipArea,
                   lv_color_t bg,
                   lv_color_t border,
                   lv_coord_t radius,
                   lv_color_t textCol,
                   const char* txt);
  void DrawPadlock(lv_coord_t cx, lv_coord_t topY, const lv_area_t* clipArea, lv_color_t color);

  void DrawMainMenu(const lv_area_t* clipArea,
                    const char* title,
                    const char* subtitle,
                    bool hasActiveSave,
                    const char* continueSub,
                    uint32_t highScore);
  MenuAction HitTestMainMenu(lv_coord_t x, lv_coord_t y, bool hasActiveSave);

  // 4x2 level picker (levels 1..8)
  lv_area_t LevelTileArea(uint8_t idx);
  void DrawLevelSelect(const lv_area_t* clipArea, uint8_t unlockedLevels, uint32_t highScore);
  int8_t HitTestLevelSelect(lv_coord_t x, lv_coord_t y, uint8_t unlockedLevels);

  // Shared 48h Bento histogram & empty-state helpers (Electricity + UvIndex + Stocks)
  struct HistogramLevelStyle {
    lv_color_t fg;
    lv_color_t bg;
    lv_color_t border;
    lv_color_t dim;
    const char* label;
  };

  void DrawEmptyDataScreen(const lv_area_t* clipArea, const char* title, const char* headline);
  bool ScrubHistogramHour(lv_coord_t x, lv_coord_t y, int8_t& selectedHour);
  void DrawHistogram24Card(const lv_area_t* clipArea,
                           bool viewingTomorrow,
                           uint8_t curHour,
                           int8_t selectedHour,
                           const uint16_t values[24],
                           const uint8_t levels[24],
                           uint16_t unavailableVal,
                           uint16_t minScaleMax,
                           const HistogramLevelStyle styles[5],
                           const char* rightHeader,
                           const char* emptyTomorrowSub);
}
