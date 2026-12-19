#include "displayapp/screens/Yahtzee.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <FreeRTOS.h>
#include <task.h>

using namespace Pinetime::Applications::Screens;

static_assert(sizeof(Yahtzee) <= 512, "Yahtzee must stay lean on FreeRTOS heap");

namespace {
  constexpr const char* kSavePath = "/yahtzee.sav";
  constexpr uint32_t kSaveMagic = 0x595A5431u; // "YZT1"
  constexpr uint8_t kSaveVersion = 1;

  // Bento Dark palette (matches AtAGlance)
  constexpr lv_color_t kColorBg = LV_COLOR_MAKE(0x04, 0x05, 0x08);
  constexpr lv_color_t kColorPanel = LV_COLOR_MAKE(0x1A, 0x1D, 0x24);
  constexpr lv_color_t kColorPanelBorder = LV_COLOR_MAKE(0x2E, 0x34, 0x40);
  constexpr lv_color_t kColorRowAlt = LV_COLOR_MAKE(0x12, 0x15, 0x1B);
  constexpr lv_color_t kColorWhite = LV_COLOR_MAKE(0xF8, 0xF9, 0xFA);
  constexpr lv_color_t kColorMuted = LV_COLOR_MAKE(0x8B, 0x94, 0x9E);
  constexpr lv_color_t kColorDim = LV_COLOR_MAKE(0x45, 0x4D, 0x59);
  constexpr lv_color_t kColorCyan = LV_COLOR_MAKE(0x52, 0xD1, 0xFF);
  constexpr lv_color_t kColorAmber = LV_COLOR_MAKE(0xFF, 0xA7, 0x26);
  constexpr lv_color_t kColorGold = LV_COLOR_MAKE(0xFF, 0xD1, 0x66);
  constexpr lv_color_t kColorGreen = LV_COLOR_MAKE(0x2E, 0xE0, 0x76);
  constexpr lv_color_t kColorGreenBg = LV_COLOR_MAKE(0x10, 0x2C, 0x1E);
  constexpr lv_color_t kColorPreviewBg = LV_COLOR_MAKE(0x14, 0x29, 0x38);
  constexpr lv_color_t kColorBestBg = LV_COLOR_MAKE(0x11, 0x30, 0x22);
  constexpr lv_color_t kColorArmedBg = LV_COLOR_MAKE(0x33, 0x25, 0x06);
  constexpr lv_color_t kColorDieBg = LV_COLOR_MAKE(0xF2, 0xF4, 0xF8);
  constexpr lv_color_t kColorDieBorder = LV_COLOR_MAKE(0xCB, 0xD2, 0xD9);
  constexpr lv_color_t kColorDiePip = LV_COLOR_MAKE(0x0B, 0x0E, 0x14);
  constexpr lv_color_t kColorDieLockBg = LV_COLOR_MAKE(0x2B, 0x22, 0x14);

  constexpr const char* kUpperNames[6] = {"Ones", "Twos", "Threes", "Fours", "Fives", "Sixes"};
  constexpr const char* kLowerNames[7] = {"3 of Kind", "4 of Kind", "Full House", "Sm Str", "Lg Str", "Yahtzee", "Chance"};
  constexpr const char* kShortCatNames[13] = {"1s", "2s", "3s", "4s", "5s", "6s", "3K", "4K", "FH", "SS", "LS", "YZ", "CH"};
  constexpr const char* kAiNames[3] = {"EASY", "MED", "HARD"};

  constexpr lv_area_t kAreaMenuContinue = {14, 72, 226, 126};
  constexpr lv_area_t kAreaMenuNew = {14, 136, 226, 178};
  constexpr lv_coord_t kDiceTileW = 72;
  constexpr lv_coord_t kDiceTileH = 72;
  constexpr lv_coord_t kDiceGapX = 6;
  constexpr lv_coord_t kDiceGapY = 10;
  constexpr lv_coord_t kDiceX0 = 6;
  constexpr lv_coord_t kDiceY0 = 40;

  constexpr lv_area_t kAreaGoAgain = {14, 148, 226, 188};
  constexpr lv_area_t kAreaGoMenu = {14, 196, 226, 230};

  // Pip positions as percentages (0..100) inside die inner box
  struct PipPos {
    uint8_t x;
    uint8_t y;
  };
  constexpr PipPos kPipLayouts[6][6] = {
    {{50, 50}},
    {{27, 27}, {73, 73}},
    {{27, 27}, {50, 50}, {73, 73}},
    {{27, 27}, {73, 27}, {27, 73}, {73, 73}},
    {{27, 27}, {73, 27}, {50, 50}, {27, 73}, {73, 73}},
    {{27, 23}, {73, 23}, {27, 50}, {73, 50}, {27, 77}, {73, 77}},
  };
  constexpr uint8_t kPipCounts[6] = {1, 2, 3, 4, 5, 6};

  uint32_t ComputeChecksum(const void* data, size_t len) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
      h ^= bytes[i];
      h *= 16777619u;
    }
    return h;
  }

  bool PointInArea(const lv_area_t& a, lv_coord_t x, lv_coord_t y) {
    return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
  }

  lv_area_t AiButtonArea(uint8_t idx) {
    constexpr lv_coord_t gap = 6;
    constexpr lv_coord_t bw = (212 - 2 * gap) / 3; // 66
    const lv_coord_t x1 = static_cast<lv_coord_t>(14 + idx * (bw + gap));
    return {x1, 202, static_cast<lv_coord_t>(x1 + bw), 230};
  }

  lv_area_t DiceTileArea(uint8_t idx) {
    const lv_coord_t c = static_cast<lv_coord_t>(idx % 3);
    const lv_coord_t r = static_cast<lv_coord_t>(idx / 3);
    const lv_coord_t x1 = static_cast<lv_coord_t>(kDiceX0 + c * (kDiceTileW + kDiceGapX));
    const lv_coord_t y1 = static_cast<lv_coord_t>(kDiceY0 + r * (kDiceTileH + kDiceGapY));
    return {x1, y1, static_cast<lv_coord_t>(x1 + kDiceTileW - 1), static_cast<lv_coord_t>(y1 + kDiceTileH - 1)};
  }

  void CountFaces(const uint8_t dice[5], uint8_t counts[7], uint8_t& sum) {
    for (int i = 0; i < 7; ++i) {
      counts[i] = 0;
    }
    sum = 0;
    for (int i = 0; i < 5; ++i) {
      const uint8_t d = dice[i];
      if (d >= 1 && d <= 6) {
        counts[d]++;
        sum = static_cast<uint8_t>(sum + d);
      }
    }
  }

  bool HasStraightLen(const uint8_t counts[7], uint8_t need) {
    uint8_t run = 0;
    for (int f = 1; f <= 6; ++f) {
      if (counts[f] > 0) {
        run++;
        if (run >= need) {
          return true;
        }
      } else {
        run = 0;
      }
    }
    return false;
  }

  uint32_t Xorshift32(uint32_t& s) {
    uint32_t x = s;
    if (x == 0) {
      x = 0x5A17C0DEu;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s = x;
    return x;
  }

  // Evaluate category desirability for AI scoring (higher is better).
  int32_t EvalCategoryForAi(const uint8_t dice[5],
                            uint8_t cat,
                            const int8_t aiScores[13],
                            Yahtzee::AiLevel level) {
    const int32_t raw = Yahtzee::ScoreCategory(dice, cat, aiScores);
    if (level == Yahtzee::AiLevel::Easy) {
      return raw * 10 - static_cast<int32_t>(cat);
    }

    int32_t upperCur = 0;
    for (uint8_t i = 0; i < 6; ++i) {
      if (aiScores[i] >= 0) {
        upperCur += aiScores[i];
      }
    }
    const bool bonusStillReachable = (upperCur < 63);
    int32_t val = raw * 10;

    if (cat < 6) {
      const int32_t face = static_cast<int32_t>(cat + 1);
      const int32_t cnt = raw / face;
      if (level == Yahtzee::AiLevel::Med) {
        if (bonusStillReachable && cnt >= 3) {
          val += 120 + (cnt - 3) * 40;
        }
        if (raw == 0) {
          val -= face * 18;
        }
      } else {
        // Hard: strongly weight upper-bonus pace (+35) and avoid scratching high faces.
        if (bonusStillReachable) {
          if (cnt >= 4) {
            val += 240;
          } else if (cnt == 3) {
            val += 155;
          } else if (cnt == 2) {
            val -= face * 20;
          } else {
            val -= face * 38;
          }
          if (upperCur + raw >= 63) {
            val += 300;
          }
        }
        if (raw == 0 && face >= 3) {
          val -= face * 22;
        }
      }
    } else {
      if (cat == 11) { // Yahtzee
        if (raw == 50) {
          val += 600;
        } else {
          val -= (level == Yahtzee::AiLevel::Hard) ? 260 : 120;
        }
      } else if (cat == 10) { // Lg Straight
        if (raw == 40) {
          val += 180;
        } else {
          val -= (level == Yahtzee::AiLevel::Hard) ? 210 : 110;
        }
      } else if (cat == 9) { // Sm Straight
        if (raw == 30) {
          val += 90;
        } else {
          val -= (level == Yahtzee::AiLevel::Hard) ? 160 : 80;
        }
      } else if (cat == 8) { // Full House
        if (raw == 25) {
          val += 80;
        } else {
          val -= (level == Yahtzee::AiLevel::Hard) ? 140 : 70;
        }
      } else if (cat == 7) { // 4 of a kind
        if (raw == 0) {
          val -= (level == Yahtzee::AiLevel::Hard) ? 140 : 75;
        } else if (raw >= 20) {
          val += 70;
        }
      } else if (cat == 6) { // 3 of a kind
        if (raw == 0) {
          val -= (level == Yahtzee::AiLevel::Hard) ? 110 : 60;
        } else if (raw < 15 && level == Yahtzee::AiLevel::Hard) {
          val -= 55;
        }
      } else if (cat == 12) { // Chance: save for weak late hands unless sum is high
        if (level == Yahtzee::AiLevel::Hard) {
          val -= (raw < 20) ? 130 : 40;
        } else {
          val -= 45;
        }
      }
    }

    // Joker bonus incentive: if we already have Yahtzee=50, Yahtzee roll gives +100!
    if (Yahtzee::IsYahtzee(dice) && aiScores[11] == 50) {
      val += 1000;
    }

    return val;
  }

  int32_t BestCategoryEval(const uint8_t dice[5], const int8_t aiScores[13], Yahtzee::AiLevel level) {
    int32_t best = -100000;
    for (uint8_t c = 0; c < 13; ++c) {
      if (aiScores[c] >= 0) {
        continue;
      }
      const int32_t e = EvalCategoryForAi(dice, c, aiScores, level);
      if (e > best) {
        best = e;
      }
    }
    return best;
  }

  void DrawFilledRect(const lv_area_t& area,
                      const lv_area_t* clipArea,
                      lv_color_t bgColor,
                      lv_coord_t radius,
                      lv_coord_t borderWidth = 0,
                      lv_color_t borderColor = LV_COLOR_BLACK) {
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

  void DrawCircle(lv_coord_t cx, lv_coord_t cy, lv_coord_t r, const lv_area_t* clipArea, lv_color_t color, bool filled = true) {
    const lv_area_t a = {static_cast<lv_coord_t>(cx - r),
                         static_cast<lv_coord_t>(cy - r),
                         static_cast<lv_coord_t>(cx + r),
                         static_cast<lv_coord_t>(cy + r)};
    if (filled) {
      DrawFilledRect(a, clipArea, color, LV_RADIUS_CIRCLE);
    } else {
      DrawOutlineRect(a, clipArea, color, LV_RADIUS_CIRCLE, 1);
    }
  }

  lv_coord_t MeasureTextWidth(const char* txt, const lv_font_t* font) {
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
    const lv_coord_t w = MeasureTextWidth(txt, font);
    DrawTextLeft(static_cast<lv_coord_t>(rx - w), y1, y2, clipArea, font, color, txt);
  }

  void DrawTextCenter(const lv_area_t& box,
                      const lv_area_t* clipArea,
                      const lv_font_t* font,
                      lv_color_t color,
                      const char* txt) {
    const lv_coord_t w = MeasureTextWidth(txt, font);
    const lv_coord_t x = static_cast<lv_coord_t>(box.x1 + (box.x2 - box.x1 + 1 - w) / 2);
    DrawTextLeft(x, box.y1, box.y2, clipArea, font, color, txt);
  }

  void DrawDie(const lv_area_t& box, uint8_t value, bool locked, bool mini, const lv_area_t* clipArea) {
    const lv_coord_t w = static_cast<lv_coord_t>(box.x2 - box.x1 + 1);
    const lv_coord_t rad = mini ? 5 : 14;
    const lv_color_t bg = locked ? kColorDieLockBg : kColorDieBg;
    const lv_color_t bd = locked ? kColorAmber : kColorDieBorder;
    const lv_color_t pip = locked ? kColorGold : kColorDiePip;
    const lv_coord_t bw = mini ? 2 : (locked ? 3 : 2);
    DrawFilledRect(box, clipArea, bg, rad, bw, bd);

    if (value < 1 || value > 6) {
      return;
    }

    const lv_coord_t pr = mini ? 2 : 6;
    const lv_coord_t pad = mini ? 2 : 5;
    const lv_coord_t ix1 = static_cast<lv_coord_t>(box.x1 + pad);
    const lv_coord_t iy1 = static_cast<lv_coord_t>(box.y1 + pad);
    const lv_coord_t iw = static_cast<lv_coord_t>(w - 2 * pad);
    const lv_coord_t ih = static_cast<lv_coord_t>(w - 2 * pad);

    const uint8_t n = kPipCounts[value - 1];
    for (uint8_t i = 0; i < n; ++i) {
      const lv_coord_t cx = static_cast<lv_coord_t>(ix1 + (iw * kPipLayouts[value - 1][i].x) / 100);
      const lv_coord_t cy = static_cast<lv_coord_t>(iy1 + (ih * kPipLayouts[value - 1][i].y) / 100);
      DrawCircle(cx, cy, pr, clipArea, pip, true);
    }

    if (locked && !mini) {
      // Corner padlock badge tucked cleanly into top-right corner
      const lv_area_t badge = {static_cast<lv_coord_t>(box.x2 - 18),
                               static_cast<lv_coord_t>(box.y1 + 1),
                               static_cast<lv_coord_t>(box.x2 - 1),
                               static_cast<lv_coord_t>(box.y1 + 13)};
      DrawFilledRect(badge, clipArea, kColorAmber, 4);
      const lv_coord_t cx = static_cast<lv_coord_t>(box.x2 - 10);
      DrawOutlineRect({static_cast<lv_coord_t>(cx - 3),
                       static_cast<lv_coord_t>(box.y1 + 3),
                       static_cast<lv_coord_t>(cx + 3),
                       static_cast<lv_coord_t>(box.y1 + 8)},
                      clipArea,
                      kColorBg,
                      LV_RADIUS_CIRCLE,
                      1);
      DrawFilledRect({static_cast<lv_coord_t>(cx - 4),
                      static_cast<lv_coord_t>(box.y1 + 6),
                      static_cast<lv_coord_t>(cx + 4),
                      static_cast<lv_coord_t>(box.y1 + 11)},
                     clipArea,
                     kColorBg,
                     1);
    }
  }

  void DrawPageDots(uint8_t activeIdx, const lv_area_t* clipArea) {
    for (uint8_t i = 0; i < 3; ++i) {
      const lv_coord_t x = static_cast<lv_coord_t>(120 + (static_cast<int>(i) - 1) * 14);
      DrawCircle(x, 228, (i == activeIdx) ? 4 : 3, clipArea, (i == activeIdx) ? kColorCyan : kColorMuted, i == activeIdx);
    }
  }

  lv_design_res_t DesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* screen = static_cast<Yahtzee*>(obj->user_data);
    if (screen == nullptr) {
      return LV_DESIGN_RES_OK;
    }
    return screen->OnDesign(clipArea, mode);
  }

  void EventCallback(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<Yahtzee*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }
}

bool Yahtzee::IsYahtzee(const uint8_t dice[NumDice]) {
  return dice[0] >= 1 && dice[0] <= 6 && dice[0] == dice[1] && dice[1] == dice[2] && dice[2] == dice[3] && dice[3] == dice[4];
}

uint8_t Yahtzee::ScoreCategory(const uint8_t dice[NumDice], uint8_t category, const int8_t playerScores[NumCategories]) {
  uint8_t counts[7] {};
  uint8_t sum = 0;
  CountFaces(dice, counts, sum);

  if (category < 6) {
    const uint8_t face = static_cast<uint8_t>(category + 1);
    return static_cast<uint8_t>(counts[face] * face);
  }

  const bool yahtzeeNow = IsYahtzee(dice);
  const bool joker = yahtzeeNow && playerScores != nullptr && playerScores[11] >= 0 && playerScores[dice[0] - 1] >= 0;

  switch (category) {
    case 6: // 3 of a kind
      for (int f = 1; f <= 6; ++f) {
        if (counts[f] >= 3) {
          return sum;
        }
      }
      return 0;
    case 7: // 4 of a kind
      for (int f = 1; f <= 6; ++f) {
        if (counts[f] >= 4) {
          return sum;
        }
      }
      return 0;
    case 8: { // Full House
      bool has3 = false;
      bool has2 = false;
      for (int f = 1; f <= 6; ++f) {
        if (counts[f] == 3) {
          has3 = true;
        } else if (counts[f] == 2) {
          has2 = true;
        }
      }
      return (joker || (has3 && has2)) ? 25 : 0;
    }
    case 9: // Sm Straight
      return (joker || HasStraightLen(counts, 4)) ? 30 : 0;
    case 10: // Lg Straight
      return (joker || HasStraightLen(counts, 5)) ? 40 : 0;
    case 11: // Yahtzee
      return yahtzeeNow ? 50 : 0;
    case 12: // Chance
      return sum;
    default:
      return 0;
  }
}

uint8_t Yahtzee::ChooseAiCategory(const uint8_t dice[NumDice],
                                  const int8_t aiScores[NumCategories],
                                  const int8_t /*oppScores*/[NumCategories],
                                  AiLevel level) {
  uint8_t bestCat = 12;
  int32_t bestEval = -100000;
  for (uint8_t c = 0; c < NumCategories; ++c) {
    if (aiScores[c] >= 0) {
      continue;
    }
    const int32_t e = EvalCategoryForAi(dice, c, aiScores, level);
    if (e > bestEval) {
      bestEval = e;
      bestCat = c;
    }
  }
  return bestCat;
}

uint8_t Yahtzee::ChooseAiHoldMask(const uint8_t dice[NumDice],
                                  uint8_t /*rollsLeft*/,
                                  const int8_t aiScores[NumCategories],
                                  const int8_t /*oppScores*/[NumCategories],
                                  AiLevel level,
                                  uint32_t& rng) {
  uint8_t counts[7] {};
  uint8_t sum = 0;
  CountFaces(dice, counts, sum);

  auto holdFaceMask = [&](uint8_t face) -> uint8_t {
    uint8_t m = 0;
    for (uint8_t i = 0; i < NumDice; ++i) {
      if (dice[i] == face) {
        m |= static_cast<uint8_t>(1U << i);
      }
    }
    return m;
  };

  auto holdRunMask = [&](uint8_t start, uint8_t len) -> uint8_t {
    bool seen[7] {};
    uint8_t m = 0;
    for (uint8_t i = 0; i < NumDice; ++i) {
      const uint8_t d = dice[i];
      if (d >= start && d < start + len && !seen[d]) {
        seen[d] = true;
        m |= static_cast<uint8_t>(1U << i);
      }
    }
    return m;
  };

  if (IsYahtzee(dice) && (aiScores[11] < 0 || aiScores[11] == 50)) {
    return 0x1FU;
  }

  if (level == AiLevel::Easy) {
    // Simple greedy: keep highest count (tie-break highest face).
    uint8_t bestF = 0;
    uint8_t bestC = 1;
    for (uint8_t f = 1; f <= 6; ++f) {
      if (counts[f] > bestC || (counts[f] == bestC && bestC >= 2 && f > bestF)) {
        bestC = counts[f];
        bestF = f;
      }
    }
    if (bestF >= 1) {
      return holdFaceMask(bestF);
    }
    if (counts[6] > 0) {
      return holdFaceMask(6);
    }
    return 0U;
  }

  if (level == AiLevel::Med) {
    // Keep completed large straight
    if (aiScores[10] < 0 && HasStraightLen(counts, 5)) {
      return 0x1FU;
    }
    // Keep completed small straight if Large is closed or chasing Large
    if (HasStraightLen(counts, 4) && (aiScores[9] < 0 || aiScores[10] < 0)) {
      for (uint8_t s = 1; s <= 3; ++s) {
        if (counts[s] && counts[s + 1] && counts[s + 2] && counts[s + 3]) {
          return holdRunMask(s, 4);
        }
      }
    }
    // Keep full house
    bool has3 = false;
    bool has2 = false;
    for (uint8_t f = 1; f <= 6; ++f) {
      if (counts[f] == 3) {
        has3 = true;
      }
      if (counts[f] == 2) {
        has2 = true;
      }
    }
    if (has3 && has2 && aiScores[8] < 0) {
      return 0x1FU;
    }
    // Keep 3/4-of-a-kind or best pair (prefer open upper face, then higher face)
    uint8_t bestF = 0;
    int32_t bestW = 0;
    for (uint8_t f = 1; f <= 6; ++f) {
      if (counts[f] >= 2) {
        int32_t w = counts[f] * 100 + f * 5;
        if (aiScores[f - 1] < 0) {
          w += 25;
        }
        if (w > bestW) {
          bestW = w;
          bestF = f;
        }
      }
    }
    if (bestF >= 1) {
      return holdFaceMask(bestF);
    }
    // Keep 3-run straight draw
    if (aiScores[9] < 0 || aiScores[10] < 0) {
      for (uint8_t s = 4; s >= 1; --s) {
        if (counts[s] && counts[s + 1] && counts[s + 2]) {
          return holdRunMask(s, 3);
        }
      }
    }
    return (counts[6] > 0) ? holdFaceMask(6) : ((counts[5] > 0) ? holdFaceMask(5) : 0U);
  }

  // Hard: evaluate all 32 keep masks via exact enumeration (k <= 2 rerolls) or deterministic sampling (k >= 3).
  uint8_t bestMask = 0x1FU;
  int32_t bestScore = -1000000;

  for (uint8_t mask = 0; mask < 32; ++mask) {
    uint8_t rerollIdx[NumDice];
    uint8_t k = 0;
    for (uint8_t i = 0; i < NumDice; ++i) {
      if ((mask & (1U << i)) == 0) {
        rerollIdx[k++] = i;
      }
    }

    uint8_t trial[NumDice];
    std::memcpy(trial, dice, NumDice);
    int32_t total = 0;
    int32_t trials = 0;

    if (k == 0) {
      total = BestCategoryEval(trial, aiScores, level);
      trials = 1;
    } else if (k == 1) {
      for (uint8_t a = 1; a <= 6; ++a) {
        trial[rerollIdx[0]] = a;
        total += BestCategoryEval(trial, aiScores, level);
      }
      trials = 6;
    } else if (k == 2) {
      for (uint8_t a = 1; a <= 6; ++a) {
        trial[rerollIdx[0]] = a;
        for (uint8_t b = 1; b <= 6; ++b) {
          trial[rerollIdx[1]] = b;
          total += BestCategoryEval(trial, aiScores, level);
        }
      }
      trials = 36;
    } else {
      uint32_t localRng = 0x9E3779B9u ^ (static_cast<uint32_t>(mask) * 2654435761u) ^ rng;
      constexpr int32_t kSamples = 40;
      for (int32_t s = 0; s < kSamples; ++s) {
        for (uint8_t j = 0; j < k; ++j) {
          trial[rerollIdx[j]] = static_cast<uint8_t>((Xorshift32(localRng) % 6U) + 1U);
        }
        total += BestCategoryEval(trial, aiScores, level);
      }
      trials = kSamples;
    }

    const int32_t avg = total / trials;
    if (avg > bestScore) {
      bestScore = avg;
      bestMask = mask;
    }
  }
  Xorshift32(rng);
  return bestMask;
}

Yahtzee::Yahtzee(Controllers::FS& filesystem, Controllers::MotorController& motorController)
  : filesystem {filesystem},
    motorController {motorController} {
  rngState ^= static_cast<uint32_t>(xTaskGetTickCount()) * 2654435761u;
  if (rngState == 0) {
    rngState = 0x5A17C0DEu;
  }

  for (int p = 0; p < 2; ++p) {
    for (int c = 0; c < NumCategories; ++c) {
      scores[p][c] = -1;
    }
  }

  LoadSave();
  UpdateHandSummary();

  canvasObj = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_pos(canvasObj, 0, 0);
  lv_obj_set_size(canvasObj, 240, 240);
  lv_obj_set_click(canvasObj, true);
  canvasObj->user_data = this;
  lv_obj_set_design_cb(canvasObj, DesignCallback);
  lv_obj_set_event_cb(canvasObj, EventCallback);
  lv_obj_invalidate(canvasObj);

  taskRefresh = lv_task_create(RefreshTaskCallback, 60, LV_TASK_PRIO_MID, this);
}

Yahtzee::~Yahtzee() {
  if (saveDirty) {
    WriteSave();
  }
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void Yahtzee::LoadSave() {
  lfs_file_t file;
  if (filesystem.FileOpen(&file, kSavePath, LFS_O_RDONLY) != LFS_ERR_OK) {
    return;
  }
  SaveData data {};
  const int n = filesystem.FileRead(&file, reinterpret_cast<uint8_t*>(&data), sizeof(data));
  filesystem.FileClose(&file);

  if (n != static_cast<int>(sizeof(data)) || data.magic != kSaveMagic || data.version != kSaveVersion) {
    return;
  }
  const uint32_t expect = ComputeChecksum(&data, offsetof(SaveData, checksum));
  if (data.checksum != expect || data.aiLevel > 2 || data.round > NumRounds || data.turn > 1 || data.rollsLeft > MaxRolls) {
    return;
  }

  aiLevel = static_cast<AiLevel>(data.aiLevel);
  std::memcpy(highScore, data.highScore, sizeof(highScore));
  hasActiveGame = (data.hasActiveGame != 0) && (data.round < NumRounds);

  if (hasActiveGame) {
    round = data.round;
    turn = data.turn;
    rollsLeft = data.rollsLeft;
    hasRolled = (data.hasRolled != 0);
    std::memcpy(dice, data.dice, NumDice);
    for (uint8_t i = 0; i < NumDice; ++i) {
      if (dice[i] < 1 || dice[i] > 6) {
        dice[i] = 1;
      }
      locked[i] = (data.locked[i] != 0);
      animDice[i] = dice[i];
    }
    std::memcpy(scores, data.scores, sizeof(scores));
    std::memcpy(yahtzeeBonus, data.yahtzeeBonus, sizeof(yahtzeeBonus));
    if (turn == 1) {
      // Resume cleanly into AI's turn
      aiPhase = AiPhase::Rolling;
      aiNextTick = xTaskGetTickCount() + pdMS_TO_TICKS(500);
    }
  }
}

void Yahtzee::WriteSave() {
  SaveData data {};
  data.magic = kSaveMagic;
  data.version = kSaveVersion;
  data.hasActiveGame = hasActiveGame ? 1 : 0;
  data.aiLevel = static_cast<uint8_t>(aiLevel);
  data.round = round;
  data.turn = turn;
  data.rollsLeft = rollsLeft;
  data.hasRolled = hasRolled ? 1 : 0;
  std::memcpy(data.dice, dice, NumDice);
  for (uint8_t i = 0; i < NumDice; ++i) {
    data.locked[i] = locked[i] ? 1 : 0;
  }
  std::memcpy(data.scores, scores, sizeof(scores));
  std::memcpy(data.yahtzeeBonus, yahtzeeBonus, sizeof(yahtzeeBonus));
  std::memcpy(data.highScore, highScore, sizeof(highScore));
  data.checksum = ComputeChecksum(&data, offsetof(SaveData, checksum));

  lfs_file_t file;
  if (filesystem.FileOpen(&file, kSavePath, LFS_O_RDWR | LFS_O_CREAT | LFS_O_TRUNC) != LFS_ERR_OK) {
    return;
  }
  filesystem.FileWrite(&file, reinterpret_cast<const uint8_t*>(&data), sizeof(data));
  filesystem.FileClose(&file);
  saveDirty = false;
}

uint32_t Yahtzee::NextRand() {
  return Xorshift32(rngState);
}

void Yahtzee::PlayHaptic(uint8_t ms) {
  motorController.RunUiHaptic(ms);
}

uint16_t Yahtzee::UpperSum(uint8_t player) const {
  uint16_t sum = 0;
  for (uint8_t i = 0; i < NumUpper; ++i) {
    if (scores[player][i] >= 0) {
      sum = static_cast<uint16_t>(sum + scores[player][i]);
    }
  }
  return sum;
}

uint16_t Yahtzee::UpperBonus(uint8_t player) const {
  return (UpperSum(player) >= 63) ? 35 : 0;
}

uint16_t Yahtzee::LowerSum(uint8_t player) const {
  uint16_t sum = 0;
  for (uint8_t i = NumUpper; i < NumCategories; ++i) {
    if (scores[player][i] >= 0) {
      sum = static_cast<uint16_t>(sum + scores[player][i]);
    }
  }
  return static_cast<uint16_t>(sum + yahtzeeBonus[player] * 100U);
}

uint16_t Yahtzee::GrandTotal(uint8_t player) const {
  return static_cast<uint16_t>(UpperSum(player) + UpperBonus(player) + LowerSum(player));
}

void Yahtzee::SetStatusMsg(const char* msg, uint32_t durationMs) {
  std::strncpy(statusBuf, msg, sizeof(statusBuf) - 1);
  statusBuf[sizeof(statusBuf) - 1] = '\0';
  hasTempStatus = true;
  statusUntilTick = xTaskGetTickCount() + pdMS_TO_TICKS(durationMs);
  if (canvasObj != nullptr) {
    const lv_area_t strip = {0, 196, 239, 218};
    lv_obj_invalidate_area(canvasObj, &strip);
  }
}

void Yahtzee::UpdateHandSummary() {
  if (hasTempStatus) {
    return;
  }
  if (!hasRolled) {
    std::strncpy(statusBuf, "TAP ROLL TO START", sizeof(statusBuf) - 1);
    statusBuf[sizeof(statusBuf) - 1] = '\0';
    return;
  }
  if (turn == 1) {
    std::snprintf(statusBuf, sizeof(statusBuf), "AI %s TURN", kAiNames[static_cast<uint8_t>(aiLevel)]);
    return;
  }
  uint8_t counts[7] {};
  uint8_t sum = 0;
  CountFaces(dice, counts, sum);
  if (IsYahtzee(dice)) {
    std::snprintf(statusBuf, sizeof(statusBuf), "YAHTZEE!  SUM %u", static_cast<unsigned>(sum));
    return;
  }
  uint8_t bestF = 0;
  uint8_t bestC = 1;
  for (uint8_t f = 1; f <= 6; ++f) {
    if (counts[f] > bestC) {
      bestC = counts[f];
      bestF = f;
    }
  }
  if (bestC >= 2) {
    std::snprintf(statusBuf, sizeof(statusBuf), "%ux%u | SUM %u | LOCK", static_cast<unsigned>(bestC), static_cast<unsigned>(bestF), static_cast<unsigned>(sum));
  } else if (HasStraightLen(counts, 5)) {
    std::snprintf(statusBuf, sizeof(statusBuf), "LG STR! | SUM %u", static_cast<unsigned>(sum));
  } else if (HasStraightLen(counts, 4)) {
    std::snprintf(statusBuf, sizeof(statusBuf), "SM STR | SUM %u", static_cast<unsigned>(sum));
  } else {
    std::snprintf(statusBuf, sizeof(statusBuf), "SUM %u | TAP TO LOCK", static_cast<unsigned>(sum));
  }
}

void Yahtzee::StartNewGame() {
  round = 0;
  turn = 0;
  rollsLeft = MaxRolls;
  hasRolled = false;
  armedCategory = -1;
  rollAnimating = false;
  aiPhase = AiPhase::Idle;
  aiHoldMask = 0;
  hasTempStatus = false;
  hasActiveGame = true;
  for (uint8_t i = 0; i < NumDice; ++i) {
    dice[i] = static_cast<uint8_t>((NextRand() % 6U) + 1U);
    animDice[i] = dice[i];
    locked[i] = false;
  }
  for (int p = 0; p < 2; ++p) {
    yahtzeeBonus[p] = 0;
    for (int c = 0; c < NumCategories; ++c) {
      scores[p][c] = -1;
    }
  }
  RollUnlockedDice();
  saveDirty = true;
  WriteSave();
  SetPage(Page::Dice);
}

void Yahtzee::RollUnlockedDice() {
  if (rollsLeft == 0) {
    return;
  }
  for (uint8_t i = 0; i < NumDice; ++i) {
    if (!locked[i]) {
      dice[i] = static_cast<uint8_t>((NextRand() % 6U) + 1U);
    }
    animDice[i] = dice[i];
  }
  rollsLeft--;
  hasRolled = true;
  armedCategory = -1;
  hasTempStatus = false;
  rollAnimating = true;
  rollAnimFrames = 4;
  rollAnimTick = xTaskGetTickCount() + pdMS_TO_TICKS(55);
  UpdateHandSummary();
  saveDirty = true;
  if (canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

void Yahtzee::CommitScore(uint8_t player, uint8_t category) {
  if (scores[player][category] >= 0) {
    return;
  }
  if (IsYahtzee(dice) && scores[player][11] == 50) {
    yahtzeeBonus[player]++;
  }
  scores[player][category] = static_cast<int8_t>(ScoreCategory(dice, category, scores[player]));
  armedCategory = -1;
  for (uint8_t i = 0; i < NumDice; ++i) {
    locked[i] = false;
  }

  if (player == 0) {
    PlayHaptic(22);
    StartAiTurn();
  } else {
    round++;
    if (round >= NumRounds) {
      FinishGame();
    } else {
      turn = 0;
      rollsLeft = MaxRolls;
      hasRolled = false;
      aiPhase = AiPhase::ScoredBanner;
      aiNextTick = xTaskGetTickCount() + pdMS_TO_TICKS(1100);
      char msg[28];
      std::snprintf(msg, sizeof(msg), "AI: %s +%d", kShortCatNames[category], static_cast<int>(scores[1][category]));
      SetStatusMsg(msg, 1100);
      saveDirty = true;
      WriteSave();
      if (canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
    }
  }
}

void Yahtzee::StartAiTurn() {
  turn = 1;
  rollsLeft = MaxRolls;
  hasRolled = false;
  rollAnimating = false;
  for (uint8_t i = 0; i < NumDice; ++i) {
    locked[i] = false;
  }
  aiPhase = AiPhase::Rolling;
  aiNextTick = xTaskGetTickCount() + pdMS_TO_TICKS(400);
  hasTempStatus = false;
  UpdateHandSummary();
  SetPage(Page::Dice);
  saveDirty = true;
}

void Yahtzee::StepAiTurn(TickType_t now) {
  if (aiPhase == AiPhase::Idle) {
    return;
  }
  if (static_cast<int32_t>(now - aiNextTick) < 0) {
    return;
  }

  if (aiPhase == AiPhase::ScoredBanner) {
    aiPhase = AiPhase::Idle;
    hasTempStatus = false;
    UpdateHandSummary();
    if (canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
    return;
  }

  if (aiPhase == AiPhase::Rolling) {
    RollUnlockedDice();
    if (rollsLeft == 0) {
      const uint8_t cat = ChooseAiCategory(dice, scores[1], scores[0], aiLevel);
      CommitScore(1, cat);
    } else {
      aiHoldMask = ChooseAiHoldMask(dice, rollsLeft, scores[1], scores[0], aiLevel, rngState);
      if (aiHoldMask == 0x1FU) {
        const uint8_t cat = ChooseAiCategory(dice, scores[1], scores[0], aiLevel);
        CommitScore(1, cat);
      } else {
        aiPhase = AiPhase::Holding;
        aiNextTick = now + pdMS_TO_TICKS(520);
      }
    }
    return;
  }

  if (aiPhase == AiPhase::Holding) {
    for (uint8_t i = 0; i < NumDice; ++i) {
      locked[i] = (aiHoldMask & (1U << i)) != 0;
    }
    aiPhase = AiPhase::Rolling;
    aiNextTick = now + pdMS_TO_TICKS(420);
    if (canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
  }
}

void Yahtzee::FinishGame() {
  hasActiveGame = false;
  aiPhase = AiPhase::Idle;
  turn = 0;
  const uint16_t you = GrandTotal(0);
  const uint8_t idx = static_cast<uint8_t>(aiLevel);
  if (you > highScore[idx]) {
    highScore[idx] = you;
  }
  saveDirty = true;
  WriteSave();
  PlayHaptic(35);
  SetPage(Page::GameOver);
}

void Yahtzee::SetPage(Page page) {
  currentPage = page;
  if (page == Page::Dice) {
    UpdateHandSummary();
  }
  if (canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

void Yahtzee::Refresh() {
  const TickType_t now = xTaskGetTickCount();

  if (hasTempStatus && static_cast<int32_t>(now - statusUntilTick) >= 0) {
    hasTempStatus = false;
    UpdateHandSummary();
    if (currentPage == Page::Dice && canvasObj != nullptr) {
      const lv_area_t strip = {0, 196, 239, 218};
      lv_obj_invalidate_area(canvasObj, &strip);
    }
  }

  if (rollAnimating && static_cast<int32_t>(now - rollAnimTick) >= 0) {
    rollAnimFrames--;
    if (rollAnimFrames == 0) {
      rollAnimating = false;
      std::memcpy(animDice, dice, NumDice);
    } else {
      for (uint8_t i = 0; i < NumDice; ++i) {
        animDice[i] = locked[i] ? dice[i] : static_cast<uint8_t>((NextRand() % 6U) + 1U);
      }
      rollAnimTick = now + pdMS_TO_TICKS(55);
    }
    if (currentPage == Page::Dice && canvasObj != nullptr) {
      const lv_area_t grid = {0, kDiceY0 - 2, 239, kDiceY0 + 2 * kDiceTileH + kDiceGapY + 2};
      lv_obj_invalidate_area(canvasObj, &grid);
    }
  }

  if (aiPhase != AiPhase::Idle) {
    StepAiTurn(now);
  }
}

bool Yahtzee::OnTouchEvent(TouchEvents event) {
  if (currentPage == Page::Menu || currentPage == Page::GameOver) {
    return false;
  }
  if (event == TouchEvents::SwipeLeft) {
    swipeCancelledTap = true;
    PlayHaptic(10);
    if (currentPage == Page::Dice) {
      SetPage(Page::Upper);
    } else if (currentPage == Page::Upper) {
      SetPage(Page::Lower);
    } else {
      SetPage(Page::Dice);
    }
    return true;
  }
  if (event == TouchEvents::SwipeRight) {
    swipeCancelledTap = true;
    PlayHaptic(10);
    if (currentPage == Page::Dice) {
      SetPage(Page::Lower);
    } else if (currentPage == Page::Lower) {
      SetPage(Page::Upper);
    } else {
      SetPage(Page::Dice);
    }
    return true;
  }
  return false;
}

bool Yahtzee::OnButtonPushed() {
  if (currentPage != Page::Menu) {
    if (saveDirty) {
      WriteSave();
    }
    PlayHaptic(10);
    SetPage(Page::Menu);
    return true;
  }
  return false;
}

void Yahtzee::OnEvent(lv_obj_t*, lv_event_t event) {
  if (event == LV_EVENT_PRESSED) {
    swipeCancelledTap = false;
    return;
  }
  if (event != LV_EVENT_CLICKED || swipeCancelledTap) {
    return;
  }
  lv_indev_t* indev = lv_indev_get_act();
  if (indev == nullptr) {
    return;
  }
  lv_point_t pt {};
  lv_indev_get_point(indev, &pt);

  switch (currentPage) {
    case Page::Menu:
      HandleMenuTap(pt.x, pt.y);
      break;
    case Page::Dice:
      HandleDiceTap(pt.x, pt.y);
      break;
    case Page::Upper:
      HandleScoreTap(pt.x, pt.y, true);
      break;
    case Page::Lower:
      HandleScoreTap(pt.x, pt.y, false);
      break;
    case Page::GameOver:
      HandleGameOverTap(pt.x, pt.y);
      break;
  }
}

void Yahtzee::HandleMenuTap(lv_coord_t x, lv_coord_t y) {
  if (hasActiveGame && PointInArea(kAreaMenuContinue, x, y)) {
    PlayHaptic(12);
    SetPage(Page::Dice);
    return;
  }
  if (PointInArea(kAreaMenuNew, x, y)) {
    PlayHaptic(16);
    StartNewGame();
    return;
  }
  for (uint8_t i = 0; i < 3; ++i) {
    if (PointInArea(AiButtonArea(i), x, y)) {
      if (aiLevel != static_cast<AiLevel>(i)) {
        aiLevel = static_cast<AiLevel>(i);
        saveDirty = true;
        PlayHaptic(10);
        if (canvasObj != nullptr) {
          lv_obj_invalidate(canvasObj);
        }
      }
      return;
    }
  }
}

void Yahtzee::HandleDiceTap(lv_coord_t x, lv_coord_t y) {
  if (aiPhase == AiPhase::ScoredBanner) {
    // Allow instant tap to dismiss AI summary and start player's roll.
    aiPhase = AiPhase::Idle;
    hasTempStatus = false;
    UpdateHandSummary();
    if (canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
    return;
  }
  if (turn != 0) {
    return;
  }

  for (uint8_t i = 0; i < NumDice; ++i) {
    if (PointInArea(DiceTileArea(i), x, y)) {
      if (!hasRolled || rollsLeft == 0) {
        return;
      }
      locked[i] = !locked[i];
      PlayHaptic(locked[i] ? 12 : 8);
      saveDirty = true;
      if (canvasObj != nullptr) {
        const lv_area_t box = DiceTileArea(i);
        lv_obj_invalidate_area(canvasObj, &box);
      }
      return;
    }
  }

  if (PointInArea(DiceTileArea(5), x, y)) {
    if (rollsLeft > 0) {
      PlayHaptic(18);
      RollUnlockedDice();
    } else {
      PlayHaptic(10);
      SetPage(Page::Upper);
    }
  }
}

void Yahtzee::HandleScoreTap(lv_coord_t x, lv_coord_t y, bool upper) {
  if (turn != 0 || !hasRolled || x < 6 || x > 234) {
    return;
  }
  const lv_coord_t y0 = upper ? 30 : 29;
  const lv_coord_t rh = upper ? 25 : 23;
  const uint8_t count = upper ? NumUpper : (NumCategories - NumUpper);
  if (y < y0 || y >= y0 + count * rh) {
    return;
  }
  const uint8_t idx = static_cast<uint8_t>((y - y0) / rh);
  const uint8_t cat = upper ? idx : static_cast<uint8_t>(NumUpper + idx);
  if (scores[0][cat] >= 0) {
    return;
  }
  if (armedCategory == static_cast<int8_t>(cat)) {
    CommitScore(0, cat);
  } else {
    armedCategory = static_cast<int8_t>(cat);
    PlayHaptic(10);
    if (canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
  }
}

void Yahtzee::HandleGameOverTap(lv_coord_t x, lv_coord_t y) {
  if (PointInArea(kAreaGoAgain, x, y)) {
    PlayHaptic(16);
    StartNewGame();
  } else if (PointInArea(kAreaGoMenu, x, y)) {
    PlayHaptic(10);
    SetPage(Page::Menu);
  }
}

lv_design_res_t Yahtzee::OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode) {
  if (mode == LV_DESIGN_COVER_CHK) {
    return LV_DESIGN_RES_COVER;
  }
  if (mode != LV_DESIGN_DRAW_MAIN || clipArea == nullptr) {
    return LV_DESIGN_RES_OK;
  }

  DrawFilledRect({0, 0, 239, 239}, clipArea, kColorBg, 0);

  switch (currentPage) {
    case Page::Menu:
      DrawMenu(clipArea);
      break;
    case Page::Dice:
      DrawDice(clipArea);
      break;
    case Page::Upper:
      DrawUpper(clipArea);
      break;
    case Page::Lower:
      DrawLower(clipArea);
      break;
    case Page::GameOver:
      DrawGameOver(clipArea);
      break;
  }
  return LV_DESIGN_RES_OK;
}

void Yahtzee::DrawMenu(const lv_area_t* clipArea) {
  DrawDie({20, 18, 46, 44}, 5, false, true, clipArea);
  DrawDie({194, 18, 220, 44}, 6, true, true, clipArea);
  DrawTextCenter({46, 12, 194, 38}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "YAHTZEE");
  DrawTextCenter({46, 39, 194, 55}, clipArea, &jetbrains_mono_14, kColorMuted, "VS AI | 13 RDS");

  DrawFilledRect({16, 61, 224, 61}, clipArea, kColorPanelBorder, 0);

  if (hasActiveGame) {
    DrawFilledRect(kAreaMenuContinue, clipArea, kColorGreenBg, 12, 2, kColorGreen);
    DrawTextCenter({14, 75, 226, 102}, clipArea, &jetbrains_mono_bold_20, kColorGreen, "CONTINUE");
    char sub[28];
    std::snprintf(sub,
                  sizeof(sub),
                  "R%u/%u | %u-%u | %s",
                  static_cast<unsigned>(round + 1),
                  static_cast<unsigned>(NumRounds),
                  static_cast<unsigned>(GrandTotal(0)),
                  static_cast<unsigned>(GrandTotal(1)),
                  kAiNames[static_cast<uint8_t>(aiLevel)]);
    DrawTextCenter({14, 102, 226, 122}, clipArea, &jetbrains_mono_14, kColorWhite, sub);
  } else {
    DrawFilledRect(kAreaMenuContinue, clipArea, kColorPanel, 12, 1, kColorPanelBorder);
    DrawTextCenter({14, 76, 226, 102}, clipArea, &jetbrains_mono_14, kColorDim, "NO SAVED GAME");
    char best[24];
    std::snprintf(best,
                  sizeof(best),
                  "BEST %s: %u",
                  kAiNames[static_cast<uint8_t>(aiLevel)],
                  static_cast<unsigned>(highScore[static_cast<uint8_t>(aiLevel)]));
    DrawTextCenter({14, 101, 226, 121}, clipArea, &jetbrains_mono_14, kColorMuted, best);
  }

  DrawFilledRect(kAreaMenuNew, clipArea, kColorPanel, 12, 2, hasActiveGame ? kColorPanelBorder : kColorGreen);
  DrawTextCenter(kAreaMenuNew, clipArea, &jetbrains_mono_bold_20, hasActiveGame ? kColorWhite : kColorGreen, "NEW GAME");

  DrawTextCenter({14, 183, 226, 199}, clipArea, &jetbrains_mono_14, kColorMuted, "AI LEVEL");
  for (uint8_t i = 0; i < 3; ++i) {
    const lv_area_t b = AiButtonArea(i);
    const bool sel = (static_cast<uint8_t>(aiLevel) == i);
    DrawFilledRect(b, clipArea, sel ? kColorCyan : kColorPanel, 9, sel ? 2 : 1, sel ? kColorCyan : kColorPanelBorder);
    DrawTextCenter(b, clipArea, &jetbrains_mono_14, sel ? kColorBg : kColorMuted, kAiNames[i]);
  }
}

void Yahtzee::DrawDice(const lv_area_t* clipArea) {
  DrawFilledRect({0, 0, 239, 27}, clipArea, kColorPanel, 0);
  DrawFilledRect({0, 28, 239, 28}, clipArea, kColorPanelBorder, 0);

  char leftTxt[12];
  if (turn == 1) {
    std::snprintf(leftTxt, sizeof(leftTxt), "AI R%u", static_cast<unsigned>(round + 1));
    DrawTextLeft(8, 0, 27, clipArea, &jetbrains_mono_14, kColorAmber, leftTxt);
  } else {
    std::snprintf(leftTxt, sizeof(leftTxt), "R%u/%u", static_cast<unsigned>(round + 1), static_cast<unsigned>(NumRounds));
    DrawTextLeft(8, 0, 27, clipArea, &jetbrains_mono_14, kColorCyan, leftTxt);
  }
  char scoreTxt[20];
  std::snprintf(scoreTxt, sizeof(scoreTxt), "Y:%u A:%u", static_cast<unsigned>(GrandTotal(0)), static_cast<unsigned>(GrandTotal(1)));
  DrawTextRight(232, 0, 27, clipArea, &jetbrains_mono_14, kColorWhite, scoreTxt);

  for (uint8_t i = 0; i < NumDice; ++i) {
    const lv_area_t box = DiceTileArea(i);
    DrawDie(box, hasRolled ? animDice[i] : 0, locked[i], false, clipArea);
    if (!hasRolled) {
      DrawTextCenter(box, clipArea, &jetbrains_mono_bold_20, kColorDim, "?");
    }
  }

  // Tile 5: ROLL / SCORE button
  const lv_area_t rb = DiceTileArea(5);
  const bool canRoll = (turn == 0 && rollsLeft > 0);
  const bool needScore = (turn == 0 && rollsLeft == 0);
  const lv_color_t rBg = canRoll ? kColorGreenBg : (needScore ? kColorPreviewBg : kColorPanel);
  const lv_color_t rBd = canRoll ? kColorGreen : (needScore ? kColorCyan : kColorPanelBorder);
  const lv_color_t rFg = canRoll ? kColorGreen : (needScore ? kColorCyan : kColorDim);
  DrawFilledRect(rb, clipArea, rBg, 14, 2, rBd);
  DrawTextCenter({rb.x1, static_cast<lv_coord_t>(rb.y1 + 8), rb.x2, static_cast<lv_coord_t>(rb.y1 + 36)},
                 clipArea,
                 &jetbrains_mono_bold_20,
                 rFg,
                 needScore ? "PICK" : (turn == 1 ? "AI" : "ROLL"));

  const lv_coord_t dotY = static_cast<lv_coord_t>(rb.y1 + 48);
  for (uint8_t p = 0; p < 3; ++p) {
    const lv_coord_t dx = static_cast<lv_coord_t>(rb.x1 + 36 + (static_cast<int>(p) - 1) * 14);
    DrawCircle(dx, dotY, 4, clipArea, rFg, p < rollsLeft);
  }
  char leftRolls[10];
  std::snprintf(leftRolls, sizeof(leftRolls), needScore ? "SCORE" : "%u LEFT", static_cast<unsigned>(rollsLeft));
  DrawTextCenter({rb.x1, static_cast<lv_coord_t>(rb.y1 + 55), rb.x2, static_cast<lv_coord_t>(rb.y2 - 2)},
                 clipArea,
                 &jetbrains_mono_14,
                 rFg,
                 leftRolls);

  DrawTextCenter({4, 198, 235, 216}, clipArea, &jetbrains_mono_14, hasTempStatus ? kColorAmber : kColorMuted, statusBuf);
  DrawTextLeft(10, 218, 238, clipArea, &jetbrains_mono_14, kColorDim, "< L");
  DrawTextRight(230, 218, 238, clipArea, &jetbrains_mono_14, kColorDim, "U >");
  DrawPageDots(0, clipArea);
}

void Yahtzee::DrawUpper(const lv_area_t* clipArea) {
  DrawFilledRect({0, 0, 239, 25}, clipArea, kColorPanel, 0);
  DrawFilledRect({0, 26, 239, 26}, clipArea, kColorPanelBorder, 0);
  char hdr[16];
  std::snprintf(hdr, sizeof(hdr), "UPPER  R%u", static_cast<unsigned>(round + 1));
  DrawTextLeft(8, 0, 25, clipArea, &jetbrains_mono_14, kColorCyan, hdr);
  DrawTextRight(174, 0, 25, clipArea, &jetbrains_mono_14, kColorCyan, "YOU");
  DrawTextRight(230, 0, 25, clipArea, &jetbrains_mono_14, kColorAmber, "AI");

  int8_t bestCat = -1;
  uint8_t bestVal = 0;
  if (turn == 0 && hasRolled) {
    for (uint8_t i = 0; i < NumUpper; ++i) {
      if (scores[0][i] < 0) {
        const uint8_t s = ScoreCategory(dice, i, scores[0]);
        if (s > bestVal) {
          bestVal = s;
          bestCat = static_cast<int8_t>(i);
        }
      }
    }
  }

  for (uint8_t i = 0; i < NumUpper; ++i) {
    const lv_coord_t y1 = static_cast<lv_coord_t>(30 + i * 25);
    const lv_coord_t y2 = static_cast<lv_coord_t>(y1 + 22);
    const bool open = (scores[0][i] < 0);
    const bool showPreview = open && (turn == 0 && hasRolled);
    const bool isArmed = (armedCategory == static_cast<int8_t>(i));
    const bool isBest = (bestCat == static_cast<int8_t>(i) && bestVal > 0);

    if (isArmed) {
      DrawFilledRect({6, y1, 234, y2}, clipArea, kColorArmedBg, 5, 1, kColorAmber);
    } else if (showPreview) {
      DrawFilledRect({6, y1, 234, y2}, clipArea, isBest ? kColorBestBg : kColorPreviewBg, 5, isBest ? 1 : 0, kColorGreen);
    } else if ((i % 2) == 1) {
      DrawFilledRect({6, y1, 234, y2}, clipArea, kColorRowAlt, 4);
    }

    const lv_area_t chip = {10, static_cast<lv_coord_t>(y1 + 3), 27, static_cast<lv_coord_t>(y2 - 3)};
    DrawFilledRect(chip, clipArea, isArmed ? kColorAmber : (isBest ? kColorGreen : kColorPanel), 3, 1, kColorPanelBorder);
    char num[2] {static_cast<char>('1' + i), '\0'};
    DrawTextCenter(chip, clipArea, &jetbrains_mono_14, (isArmed || isBest) ? kColorBg : kColorWhite, num);

    DrawTextLeft(34, y1, y2, clipArea, &jetbrains_mono_14, isArmed ? kColorAmber : (isBest ? kColorGreen : kColorWhite), kUpperNames[i]);

    char yTxt[10];
    if (showPreview) {
      const uint8_t pv = ScoreCategory(dice, i, scores[0]);
      std::snprintf(yTxt, sizeof(yTxt), isArmed ? "[%u]" : (isBest ? "+%u" : "%u"), static_cast<unsigned>(pv));
      DrawTextRight(174, y1, y2, clipArea, &jetbrains_mono_14, isArmed ? kColorAmber : (isBest ? kColorGreen : kColorCyan), yTxt);
    } else if (scores[0][i] >= 0) {
      std::snprintf(yTxt, sizeof(yTxt), "%d", static_cast<int>(scores[0][i]));
      DrawTextRight(174, y1, y2, clipArea, &jetbrains_mono_14, kColorCyan, yTxt);
    } else {
      DrawTextRight(174, y1, y2, clipArea, &jetbrains_mono_14, kColorDim, "-");
    }

    char aTxt[8];
    if (scores[1][i] >= 0) {
      std::snprintf(aTxt, sizeof(aTxt), "%d", static_cast<int>(scores[1][i]));
      DrawTextRight(230, y1, y2, clipArea, &jetbrains_mono_14, kColorAmber, aTxt);
    } else {
      DrawTextRight(230, y1, y2, clipArea, &jetbrains_mono_14, kColorDim, "-");
    }
  }

  DrawFilledRect({6, 183, 234, 217}, clipArea, kColorPanel, 6, 1, kColorPanelBorder);
  const uint16_t u0 = UpperSum(0);
  const uint16_t u1 = UpperSum(1);
  char b0[8], b1[8], s0[8], s1[8];
  if (u0 >= 63) {
    std::strncpy(b0, "+35", sizeof(b0));
  } else {
    std::snprintf(b0, sizeof(b0), "%u/63", static_cast<unsigned>(u0));
  }
  if (u1 >= 63) {
    std::strncpy(b1, "+35", sizeof(b1));
  } else {
    std::snprintf(b1, sizeof(b1), "%u/63", static_cast<unsigned>(u1));
  }
  std::snprintf(s0, sizeof(s0), "%u", static_cast<unsigned>(u0 + UpperBonus(0)));
  std::snprintf(s1, sizeof(s1), "%u", static_cast<unsigned>(u1 + UpperBonus(1)));

  DrawTextLeft(12, 184, 199, clipArea, &jetbrains_mono_14, kColorMuted, "BONUS +35");
  DrawTextRight(174, 184, 199, clipArea, &jetbrains_mono_14, (u0 >= 63) ? kColorGreen : kColorMuted, b0);
  DrawTextRight(228, 184, 199, clipArea, &jetbrains_mono_14, (u1 >= 63) ? kColorGreen : kColorMuted, b1);

  DrawTextLeft(12, 200, 215, clipArea, &jetbrains_mono_14, kColorWhite, "UPPER SUM");
  DrawTextRight(174, 200, 215, clipArea, &jetbrains_mono_14, kColorCyan, s0);
  DrawTextRight(228, 200, 215, clipArea, &jetbrains_mono_14, kColorAmber, s1);

  DrawTextLeft(10, 218, 238, clipArea, &jetbrains_mono_14, kColorDim, "< D");
  DrawTextRight(230, 218, 238, clipArea, &jetbrains_mono_14, kColorDim, "L >");
  DrawPageDots(1, clipArea);
}

void Yahtzee::DrawLower(const lv_area_t* clipArea) {
  DrawFilledRect({0, 0, 239, 25}, clipArea, kColorPanel, 0);
  DrawFilledRect({0, 26, 239, 26}, clipArea, kColorPanelBorder, 0);
  char hdr[16];
  std::snprintf(hdr, sizeof(hdr), "LOWER  R%u", static_cast<unsigned>(round + 1));
  DrawTextLeft(8, 0, 25, clipArea, &jetbrains_mono_14, kColorCyan, hdr);
  DrawTextRight(174, 0, 25, clipArea, &jetbrains_mono_14, kColorCyan, "YOU");
  DrawTextRight(230, 0, 25, clipArea, &jetbrains_mono_14, kColorAmber, "AI");

  int8_t bestCat = -1;
  uint8_t bestVal = 0;
  if (turn == 0 && hasRolled) {
    for (uint8_t i = NumUpper; i < NumCategories; ++i) {
      if (scores[0][i] < 0) {
        const uint8_t s = ScoreCategory(dice, i, scores[0]);
        if (s > bestVal) {
          bestVal = s;
          bestCat = static_cast<int8_t>(i);
        }
      }
    }
  }

  for (uint8_t idx = 0; idx < NumCategories - NumUpper; ++idx) {
    const uint8_t cat = static_cast<uint8_t>(NumUpper + idx);
    const lv_coord_t y1 = static_cast<lv_coord_t>(29 + idx * 23);
    const lv_coord_t y2 = static_cast<lv_coord_t>(y1 + 20);
    const bool open = (scores[0][cat] < 0);
    const bool showPreview = open && (turn == 0 && hasRolled);
    const bool isArmed = (armedCategory == static_cast<int8_t>(cat));
    const bool isBest = (bestCat == static_cast<int8_t>(cat) && bestVal > 0);

    if (isArmed) {
      DrawFilledRect({6, y1, 234, y2}, clipArea, kColorArmedBg, 5, 1, kColorAmber);
    } else if (showPreview) {
      DrawFilledRect({6, y1, 234, y2}, clipArea, isBest ? kColorBestBg : kColorPreviewBg, 5, isBest ? 1 : 0, kColorGreen);
    } else if ((idx % 2) == 1) {
      DrawFilledRect({6, y1, 234, y2}, clipArea, kColorRowAlt, 4);
    }

    DrawTextLeft(12, y1, y2, clipArea, &jetbrains_mono_14, isArmed ? kColorAmber : (isBest ? kColorGreen : kColorWhite), kLowerNames[idx]);

    char yTxt[10];
    if (showPreview) {
      const uint8_t pv = ScoreCategory(dice, cat, scores[0]);
      std::snprintf(yTxt, sizeof(yTxt), isArmed ? "[%u]" : (isBest ? "+%u" : "%u"), static_cast<unsigned>(pv));
      DrawTextRight(174, y1, y2, clipArea, &jetbrains_mono_14, isArmed ? kColorAmber : (isBest ? kColorGreen : kColorCyan), yTxt);
    } else if (scores[0][cat] >= 0) {
      std::snprintf(yTxt, sizeof(yTxt), "%d", static_cast<int>(scores[0][cat]));
      DrawTextRight(174, y1, y2, clipArea, &jetbrains_mono_14, kColorCyan, yTxt);
    } else {
      DrawTextRight(174, y1, y2, clipArea, &jetbrains_mono_14, kColorDim, "-");
    }

    char aTxt[8];
    if (scores[1][cat] >= 0) {
      std::snprintf(aTxt, sizeof(aTxt), "%d", static_cast<int>(scores[1][cat]));
      DrawTextRight(230, y1, y2, clipArea, &jetbrains_mono_14, kColorAmber, aTxt);
    } else {
      DrawTextRight(230, y1, y2, clipArea, &jetbrains_mono_14, kColorDim, "-");
    }
  }

  DrawFilledRect({6, 193, 234, 217}, clipArea, kColorPanel, 6, 1, kColorCyan);
  DrawTextLeft(12, 193, 217, clipArea, &jetbrains_mono_14, kColorCyan, (yahtzeeBonus[0] || yahtzeeBonus[1]) ? "TOTAL (+B)" : "GRAND TOTAL");
  char t0[8], t1[8];
  std::snprintf(t0, sizeof(t0), "%u", static_cast<unsigned>(GrandTotal(0)));
  std::snprintf(t1, sizeof(t1), "%u", static_cast<unsigned>(GrandTotal(1)));
  DrawTextRight(174, 193, 217, clipArea, &jetbrains_mono_14, kColorCyan, t0);
  DrawTextRight(228, 193, 217, clipArea, &jetbrains_mono_14, kColorAmber, t1);

  DrawTextLeft(10, 218, 238, clipArea, &jetbrains_mono_14, kColorDim, "< U");
  DrawTextRight(230, 218, 238, clipArea, &jetbrains_mono_14, kColorDim, "D >");
  DrawPageDots(2, clipArea);
}

void Yahtzee::DrawGameOver(const lv_area_t* clipArea) {
  const uint16_t you = GrandTotal(0);
  const uint16_t ai = GrandTotal(1);
  const bool won = you > ai;
  const bool tie = you == ai;
  const lv_color_t bannerCol = won ? kColorGreen : (tie ? kColorCyan : kColorAmber);

  DrawTextCenter({10, 14, 230, 44}, clipArea, &jetbrains_mono_bold_20, bannerCol, won ? "YOU WIN!" : (tie ? "TIE GAME" : "AI WINS"));

  DrawFilledRect({14, 52, 226, 134}, clipArea, kColorPanel, 12, 1, bannerCol);
  char yLine[24], aLine[24], bLine[24];
  std::snprintf(yLine, sizeof(yLine), "YOU: %u", static_cast<unsigned>(you));
  std::snprintf(aLine, sizeof(aLine), "AI %s: %u", kAiNames[static_cast<uint8_t>(aiLevel)], static_cast<unsigned>(ai));
  std::snprintf(bLine, sizeof(bLine), "BEST %s: %u", kAiNames[static_cast<uint8_t>(aiLevel)], static_cast<unsigned>(highScore[static_cast<uint8_t>(aiLevel)]));
  DrawTextCenter({14, 58, 226, 84}, clipArea, &jetbrains_mono_bold_20, kColorCyan, yLine);
  DrawTextCenter({14, 86, 226, 108}, clipArea, &jetbrains_mono_14, kColorAmber, aLine);
  DrawTextCenter({14, 109, 226, 129}, clipArea, &jetbrains_mono_14, kColorMuted, bLine);

  DrawFilledRect(kAreaGoAgain, clipArea, kColorGreenBg, 12, 2, kColorGreen);
  DrawTextCenter(kAreaGoAgain, clipArea, &jetbrains_mono_bold_20, kColorGreen, "NEW GAME");

  DrawFilledRect(kAreaGoMenu, clipArea, kColorPanel, 12, 1, kColorPanelBorder);
  DrawTextCenter(kAreaGoMenu, clipArea, &jetbrains_mono_14, kColorWhite, "MENU");
}
