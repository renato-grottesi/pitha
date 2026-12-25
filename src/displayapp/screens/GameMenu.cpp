#include "displayapp/screens/GameMenu.h"

#include <cstdio>
#include <cstring>

namespace Pinetime::Applications::Screens::GameMenu {
  uint32_t Checksum(const void* data, size_t len) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
      h ^= bytes[i];
      h *= 16777619u;
    }
    return h;
  }

  bool LoadFile(Controllers::FS& fs, const char* path, void* out, size_t size) {
    lfs_file_t file;
    if (fs.FileOpen(&file, path, LFS_O_RDONLY) != LFS_ERR_OK) {
      return false;
    }
    const int n = fs.FileRead(&file, static_cast<uint8_t*>(out), static_cast<uint32_t>(size));
    fs.FileClose(&file);
    return n == static_cast<int>(size);
  }

  void SaveFile(Controllers::FS& fs, const char* path, const void* data, size_t size) {
    lfs_file_t file;
    if (fs.FileOpen(&file, path, LFS_O_RDWR | LFS_O_CREAT | LFS_O_TRUNC) != LFS_ERR_OK) {
      return;
    }
    fs.FileWrite(&file, static_cast<const uint8_t*>(data), static_cast<uint32_t>(size));
    fs.FileClose(&file);
  }

  bool PointInArea(const lv_area_t& a, lv_coord_t x, lv_coord_t y) {
    return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
  }

  void DrawFilledRect(const lv_area_t& area,
                      const lv_area_t* clipArea,
                      lv_color_t bgColor,
                      lv_coord_t radius,
                      lv_coord_t borderWidth,
                      lv_color_t borderColor) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = bgColor;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.radius = radius;
    dsc.border_width = borderWidth;
    if (borderWidth > 0) {
      dsc.border_color = borderColor;
      dsc.border_opa = LV_OPA_COVER;
    }
    lv_draw_rect(&area, clipArea, &dsc);
  }

  void DrawOutlineRect(const lv_area_t& area,
                       const lv_area_t* clipArea,
                       lv_color_t borderColor,
                       lv_coord_t radius,
                       lv_coord_t borderWidth) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_opa = LV_OPA_TRANSP;
    dsc.radius = radius;
    dsc.border_width = borderWidth;
    dsc.border_color = borderColor;
    dsc.border_opa = LV_OPA_COVER;
    lv_draw_rect(&area, clipArea, &dsc);
  }

  void DrawTextCenter(const lv_area_t& box,
                      const lv_area_t* clipArea,
                      const lv_font_t* font,
                      lv_color_t color,
                      const char* txt) {
    if (txt == nullptr || txt[0] == '\0') {
      return;
    }
    const lv_coord_t w = _lv_txt_get_width(txt, static_cast<uint32_t>(std::strlen(txt)), font, 0, LV_TXT_FLAG_NONE);
    const lv_coord_t h = lv_font_get_line_height(font);
    const lv_coord_t x = static_cast<lv_coord_t>(box.x1 + (box.x2 - box.x1 + 1 - w) / 2);
    const lv_coord_t y = static_cast<lv_coord_t>(box.y1 + (box.y2 - box.y1 + 1 - h) / 2);
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.color = color;
    dsc.opa = LV_OPA_COVER;
    dsc.flag = LV_TXT_FLAG_EXPAND;
    const lv_area_t coords = {x, y, 239, 239};
    lv_draw_label(&coords, clipArea, &dsc, txt, nullptr);
  }

  lv_coord_t MeasureText(const char* txt, const lv_font_t* font) {
    if (txt == nullptr || txt[0] == '\0') {
      return 0;
    }
    return _lv_txt_get_width(txt, static_cast<uint32_t>(std::strlen(txt)), font, 0, LV_TXT_FLAG_NONE);
  }

  void DrawTextLeft(lv_coord_t x,
                    lv_coord_t y1,
                    lv_coord_t y2,
                    const lv_area_t* clipArea,
                    const lv_font_t* font,
                    lv_color_t color,
                    const char* txt) {
    if (txt == nullptr || txt[0] == '\0') {
      return;
    }
    const lv_coord_t h = lv_font_get_line_height(font);
    const lv_coord_t y = static_cast<lv_coord_t>(y1 + (y2 - y1 + 1 - h) / 2);
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.color = color;
    dsc.opa = LV_OPA_COVER;
    dsc.flag = LV_TXT_FLAG_EXPAND;
    const lv_area_t coords = {x, y, 239, 239};
    lv_draw_label(&coords, clipArea, &dsc, txt, nullptr);
  }

  void DrawTextRight(lv_coord_t rx,
                     lv_coord_t y1,
                     lv_coord_t y2,
                     const lv_area_t* clipArea,
                     const lv_font_t* font,
                     lv_color_t color,
                     const char* txt) {
    const lv_coord_t w = MeasureText(txt, font);
    DrawTextLeft(static_cast<lv_coord_t>(rx - w), y1, y2, clipArea, font, color, txt);
  }

  void DrawPillBox(const lv_area_t& box,
                   const lv_area_t* clipArea,
                   lv_color_t bg,
                   lv_color_t border,
                   lv_coord_t radius,
                   lv_color_t textCol,
                   const char* txt) {
    DrawFilledRect(box, clipArea, bg, radius, 1, border);
    DrawTextCenter(box, clipArea, &jetbrains_mono_14, textCol, txt);
  }

  void DrawPadlock(lv_coord_t cx, lv_coord_t topY, const lv_area_t* clipArea, lv_color_t color) {
    DrawOutlineRect({static_cast<lv_coord_t>(cx - 5), topY, static_cast<lv_coord_t>(cx + 5), static_cast<lv_coord_t>(topY + 11)},
                    clipArea,
                    color,
                    LV_RADIUS_CIRCLE,
                    2);
    DrawFilledRect({static_cast<lv_coord_t>(cx - 7),
                    static_cast<lv_coord_t>(topY + 7),
                    static_cast<lv_coord_t>(cx + 7),
                    static_cast<lv_coord_t>(topY + 17)},
                   clipArea,
                   color,
                   2);
  }

  void DrawMainMenu(const lv_area_t* clipArea,
                    const char* title,
                    const char* subtitle,
                    bool hasActiveSave,
                    const char* continueSub,
                    uint32_t highScore) {
    DrawFilledRect({0, 0, 239, 239}, clipArea, kColorBg, 0);
    DrawTextCenter({12, 12, 228, 38}, clipArea, &jetbrains_mono_bold_20, kColorWhite, title);
    DrawTextCenter({12, 39, 228, 55}, clipArea, &jetbrains_mono_14, kColorMuted, subtitle);
    DrawFilledRect({16, 61, 224, 61}, clipArea, kColorBorder, 0);

    if (hasActiveSave) {
      DrawFilledRect(kAreaContinue, clipArea, kColorGreenBg, 12, 2, kColorGreen);
      DrawTextCenter({14, 74, 226, 102}, clipArea, &jetbrains_mono_bold_20, kColorGreen, "CONTINUE");
      DrawTextCenter({14, 102, 226, 122}, clipArea, &jetbrains_mono_14, kColorWhite, continueSub);
    } else {
      DrawFilledRect(kAreaContinue, clipArea, kColorPanel, 12, 1, kColorBorder);
      DrawTextCenter(kAreaContinue, clipArea, &jetbrains_mono_14, kColorDim, "NO SAVED GAME");
    }

    DrawFilledRect(kAreaNewGame, clipArea, kColorPanel, 12, 2, hasActiveSave ? kColorBorder : kColorGreen);
    DrawTextCenter(kAreaNewGame, clipArea, &jetbrains_mono_bold_20, hasActiveSave ? kColorWhite : kColorGreen, "NEW GAME");

    DrawFilledRect(kAreaBestBar, clipArea, kColorPanel, 9, 1, kColorBorder);
    char bestBuf[24];
    std::snprintf(bestBuf, sizeof(bestBuf), "BEST: %lu", static_cast<unsigned long>(highScore));
    DrawTextCenter(kAreaBestBar, clipArea, &jetbrains_mono_14, kColorCyan, bestBuf);
  }

  MenuAction HitTestMainMenu(lv_coord_t x, lv_coord_t y, bool hasActiveSave) {
    if (hasActiveSave && PointInArea(kAreaContinue, x, y)) {
      return MenuAction::Continue;
    }
    if (PointInArea(kAreaNewGame, x, y)) {
      return MenuAction::NewGame;
    }
    return MenuAction::None;
  }

  lv_area_t LevelTileArea(uint8_t idx) {
    constexpr lv_coord_t tileW = 50;
    constexpr lv_coord_t tileH = 56;
    constexpr lv_coord_t gap = 6;
    constexpr lv_coord_t x0 = 11;
    constexpr lv_coord_t y0 = 54;
    const lv_coord_t c = static_cast<lv_coord_t>(idx % 4);
    const lv_coord_t r = static_cast<lv_coord_t>(idx / 4);
    const lv_coord_t x1 = static_cast<lv_coord_t>(x0 + c * (tileW + gap));
    const lv_coord_t y1 = static_cast<lv_coord_t>(y0 + r * (tileH + 10));
    return {x1, y1, static_cast<lv_coord_t>(x1 + tileW - 1), static_cast<lv_coord_t>(y1 + tileH - 1)};
  }

  void DrawLevelSelect(const lv_area_t* clipArea, uint8_t unlockedLevels, uint32_t highScore) {
    DrawFilledRect({0, 0, 239, 239}, clipArea, kColorBg, 0);
    DrawTextCenter({12, 10, 228, 36}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "SELECT LEVEL");
    DrawFilledRect({16, 42, 224, 42}, clipArea, kColorBorder, 0);

    for (uint8_t i = 0; i < 8; ++i) {
      const lv_area_t b = LevelTileArea(i);
      const bool unlocked = (i < unlockedLevels);
      if (unlocked) {
        const bool isNewest = (i + 1 == unlockedLevels);
        DrawFilledRect(b, clipArea, isNewest ? kColorGreenBg : kColorPanel, 10, 2, isNewest ? kColorGreen : kColorCyan);
        char num[3];
        std::snprintf(num, sizeof(num), "%u", static_cast<unsigned>(i + 1));
        DrawTextCenter(b, clipArea, &jetbrains_mono_bold_20, isNewest ? kColorGreen : kColorWhite, num);
      } else {
        DrawFilledRect(b, clipArea, kColorPanel, 10, 1, kColorBorder);
        const lv_coord_t cx = static_cast<lv_coord_t>((b.x1 + b.x2) / 2);
        const lv_coord_t topY = static_cast<lv_coord_t>(b.y1 + 19);
        DrawPadlock(cx, topY, clipArea, kColorDim);
      }
    }

    char footer[28];
    std::snprintf(footer,
                  sizeof(footer),
                  "UNLOCKED %u/8 | B:%lu",
                  static_cast<unsigned>(unlockedLevels),
                  static_cast<unsigned long>(highScore));
    DrawFilledRect({14, 192, 226, 224}, clipArea, kColorPanel, 9, 1, kColorBorder);
    DrawTextCenter({14, 192, 226, 224}, clipArea, &jetbrains_mono_14, kColorMuted, footer);
  }

  int8_t HitTestLevelSelect(lv_coord_t x, lv_coord_t y, uint8_t unlockedLevels) {
    for (uint8_t i = 0; i < 8; ++i) {
      if (i < unlockedLevels && PointInArea(LevelTileArea(i), x, y)) {
        return static_cast<int8_t>(i);
      }
    }
    return -1;
  }
}
