#include "displayapp/screens/Electricity.h"
#include "components/calendar/CalendarController.h"
#include "displayapp/screens/BentoUi.h"
#include "displayapp/screens/GameMenu.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

using namespace Pinetime::Applications::Screens;
using CalCtrl = Pinetime::Controllers::CalendarController;

static_assert(sizeof(Electricity) <= 448, "Electricity must stay lean on FreeRTOS heap");

namespace {
  using GameMenu::DrawFilledRect;
  using GameMenu::DrawPillBox;
  using GameMenu::DrawTextCenter;
  using GameMenu::DrawTextLeft;
  using GameMenu::DrawTextRight;

  struct LevelStyle {
    lv_color_t fg;
    lv_color_t bg;
    lv_color_t border;
    lv_color_t dim;
    const char* label;
  };

  constexpr LevelStyle kLevelStyles[5] = {
    {BentoUi::kGreen, BentoUi::kGreenBg, BentoUi::kGreen, LV_COLOR_MAKE(0x15, 0x54, 0x3D), "CHEAP"},
    {BentoUi::kCyan, BentoUi::kCyanBg, BentoUi::kCyan, LV_COLOR_MAKE(0x16, 0x4C, 0x63), "NORM"},
    {BentoUi::kAmber, BentoUi::kAmberBg, BentoUi::kAmber, LV_COLOR_MAKE(0x62, 0x42, 0x0E), "HIGH"},
    {BentoUi::kCoral, BentoUi::kCoralBg, BentoUi::kCoral, LV_COLOR_MAKE(0x64, 0x2D, 0x35), "PEAK"},
    {BentoUi::kMuted, BentoUi::kSurface2, BentoUi::kBorder, LV_COLOR_MAKE(0x3B, 0x40, 0x4A), "WAIT"},
  };

  __attribute__((optimize("Os"))) const LevelStyle& StyleForLevel(uint8_t lvl) {
    return (lvl < 4u) ? kLevelStyles[lvl] : kLevelStyles[4];
  }

  __attribute__((optimize("Os"))) void FormatPriceKr(uint16_t ore, char* out, size_t cap) {
    if (ore == Electricity::kUnavailableU16) {
      std::snprintf(out, cap, "--.-- kr");
    } else if (ore >= 1000u) {
      const unsigned tenths = static_cast<unsigned>((ore + 5u) / 10u);
      std::snprintf(out, cap, "%u.%u kr", tenths / 10u, tenths % 10u);
    } else {
      std::snprintf(out, cap, "%u.%02u kr", static_cast<unsigned>(ore / 100u), static_cast<unsigned>(ore % 100u));
    }
  }

  __attribute__((optimize("Os"))) lv_design_res_t DesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* screen = static_cast<Electricity*>(obj->user_data);
    if (screen == nullptr) {
      return LV_DESIGN_RES_OK;
    }
    return screen->OnDesign(clipArea, mode);
  }

  __attribute__((optimize("Os"))) void EventCallback(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<Electricity*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }
}

__attribute__((optimize("Os"))) Electricity::Electricity(Controllers::FS& filesystem,
                                                         Controllers::DateTime& dateTimeController,
                                                         Controllers::MotorController& motorController)
  : filesystem {filesystem},
    dateTimeController {dateTimeController},
    motorController {motorController} {

  lastSeenMinute = dateTimeController.Minutes();
  LoadFromFlash();
  UpdateDayWindow();

  canvasObj = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_pos(canvasObj, 0, 0);
  lv_obj_set_size(canvasObj, 240, 240);
  lv_obj_set_click(canvasObj, true);
  canvasObj->user_data = this;
  lv_obj_set_design_cb(canvasObj, DesignCallback);
  lv_obj_set_event_cb(canvasObj, EventCallback);
  lv_obj_invalidate(canvasObj);

  taskRefresh = lv_task_create(RefreshTaskCallback, 500, LV_TASK_PRIO_MID, this);
}

__attribute__((optimize("Os"))) Electricity::~Electricity() {
  if (taskRefresh != nullptr) {
    lv_task_del(taskRefresh);
  }
  lv_obj_clean(lv_scr_act());
}

__attribute__((optimize("Os"))) void Electricity::LoadFromFlash() {
  PowerFile candidate {};
  if (GameMenu::LoadFile(filesystem, kPowerPath, &candidate, sizeof(candidate)) &&
      candidate.hdr.magic == kPowerMagic && candidate.hdr.version == kPowerVersion &&
      candidate.hdr.meterCount >= 1u && candidate.hdr.meterCount <= 2u) {
    const uint32_t crc = CalCtrl::Crc32Update(
      0u, reinterpret_cast<const uint8_t*>(candidate.meters), sizeof(candidate.meters));
    if (crc == candidate.hdr.payloadCrc32) {
      file = candidate;
      fileValid = true;
      if (activeMeter >= file.hdr.meterCount) {
        activeMeter = 0;
      }
      return;
    }
  }
  if (!fileValid) {
    file = {};
  }
}

__attribute__((optimize("Os"))) void Electricity::UpdateDayWindow() {
  curHour = static_cast<uint8_t>(dateTimeController.Hours() % 24u);
  if (!fileValid) {
    dataActive = false;
    return;
  }
  const uint32_t curEpochDay = CalCtrl::DaysFromCivil(
    dateTimeController.Year(), static_cast<int32_t>(dateTimeController.Month()), dateTimeController.Day());
  if (curEpochDay > 0u && curEpochDay == file.hdr.todayEpochDay) {
    dayBaseOffset = 0u;
    dataActive = true;
  } else if (curEpochDay > 0u && curEpochDay == file.hdr.todayEpochDay + 1u) {
    dayBaseOffset = 24u;
    dataActive = true;
  } else {
    dataActive = false;
  }
}

__attribute__((optimize("Os"))) uint16_t Electricity::SlotOre(const PowerMeter& m, uint8_t vIdx) const {
  const uint8_t rawIdx = static_cast<uint8_t>(dayBaseOffset + vIdx);
  return (rawIdx < 48u) ? m.pricesOre[rawIdx] : kUnavailableU16;
}

__attribute__((optimize("Os"))) uint8_t Electricity::SlotLevel(const PowerMeter& m, uint8_t vIdx) const {
  const uint8_t rawIdx = static_cast<uint8_t>(dayBaseOffset + vIdx);
  if (rawIdx >= 48u || m.pricesOre[rawIdx] == kUnavailableU16) {
    return kUnavailableLevel;
  }
  return (m.levels[rawIdx] < 4u) ? m.levels[rawIdx] : 1u;
}

__attribute__((optimize("Os"))) void Electricity::Refresh() {
  const uint8_t curMin = dateTimeController.Minutes();
  if (curMin != lastSeenMinute) {
    lastSeenMinute = curMin;
    emptyRetryTicks = 0;
    LoadFromFlash();
    UpdateDayWindow();
    if (canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
  } else if (!dataActive && ++emptyRetryTicks >= 10u) {
    emptyRetryTicks = 0;
    LoadFromFlash();
    UpdateDayWindow();
    if (dataActive && canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
  }
}

__attribute__((optimize("Os"))) bool Electricity::ScrubSparkline(lv_coord_t x, lv_coord_t y) {
  if (!dataActive || y < 40 || y > 155) {
    return false;
  }
  int h = (x <= 12) ? 0 : ((static_cast<int>(x) - 12) / 9);
  h = std::clamp(h, 0, 23);
  if (selectedHour != static_cast<int8_t>(h)) {
    selectedHour = static_cast<int8_t>(h);
    if (canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
  }
  return true;
}

__attribute__((optimize("Os"))) bool Electricity::OnTouchEvent(TouchEvents event) {
  if (!dataActive) {
    return false;
  }
  if (event == TouchEvents::SwipeLeft) {
    swipeActive = true;
    if (!viewingTomorrow || selectedHour != -1) {
      viewingTomorrow = true;
      selectedHour = -1;
      if (canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
    }
    return true;
  }
  if (event == TouchEvents::SwipeRight && viewingTomorrow) {
    swipeActive = true;
    viewingTomorrow = false;
    selectedHour = -1;
    if (canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
    return true;
  }
  return false;
}

__attribute__((optimize("Os"))) bool Electricity::OnTouchEvent(uint16_t x, uint16_t y) {
  if (!swipeActive) {
    ScrubSparkline(static_cast<lv_coord_t>(x), static_cast<lv_coord_t>(y));
  }
  return false;
}

__attribute__((optimize("Os"))) void Electricity::OnEvent(lv_obj_t* /*obj*/, lv_event_t event) {
  lv_indev_t* indev = lv_indev_get_act();
  lv_point_t pt {};
  if (indev != nullptr) {
    lv_indev_get_point(indev, &pt);
  }

  if (event == LV_EVENT_PRESSED) {
    swipeActive = false;
    ScrubSparkline(pt.x, pt.y);
    return;
  }
  if (event != LV_EVENT_CLICKED || swipeActive || !dataActive) {
    return;
  }

  if (pt.y <= 35) {
    if (selectedHour != -1) {
      selectedHour = -1;
      if (canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
    }
  } else if (pt.y >= 40 && pt.y <= 155) {
    ScrubSparkline(pt.x, pt.y);
  } else if (pt.y >= 196 && file.hdr.meterCount >= 2u) {
    activeMeter = static_cast<uint8_t>((activeMeter + 1u) % file.hdr.meterCount);
    motorController.RunUiHaptic(12);
    if (canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
  }
}

__attribute__((optimize("Os"))) void Electricity::DrawEmptyState(const lv_area_t* clipArea) const {
  DrawFilledRect({4, 3, 235, 33}, clipArea, BentoUi::kBarBg, 8, 1, BentoUi::kBarBorder);
  DrawTextLeft(11, 3, 33, clipArea, &jetbrains_mono_14, BentoUi::kCyan, "ELECTRICITY");
  DrawPillBox({165, 7, 230, 29}, clipArea, BentoUi::kSurface2, BentoUi::kBorder, 6, BentoUi::kMuted, "WAIT");

  DrawFilledRect({4, 37, 235, 236}, clipArea, BentoUi::kSurface, 10, 1, BentoUi::kBorder);
  DrawTextCenter({8, 104, 231, 132}, clipArea, &jetbrains_mono_bold_20, LV_COLOR_WHITE, "No price data");
  DrawTextCenter({8, 138, 231, 160}, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "Connect Home Assistant");
}

__attribute__((optimize("Os"))) void Electricity::DrawTopPriceBar(const PowerMeter& m, const lv_area_t* clipArea) const {
  DrawFilledRect({4, 3, 235, 33}, clipArea, BentoUi::kBarBg, 8, 1, BentoUi::kBarBorder);

  uint16_t dispOre = kUnavailableU16;
  uint8_t dispLvl = kUnavailableLevel;
  char slotBuf[24];

  if (selectedHour >= 0) {
    const auto vIdx = static_cast<uint8_t>((viewingTomorrow ? 24 : 0) + selectedHour);
    dispOre = SlotOre(m, vIdx);
    dispLvl = SlotLevel(m, vIdx);
    std::snprintf(slotBuf, sizeof(slotBuf), "%02u:00", static_cast<unsigned>(selectedHour));
  } else if (!viewingTomorrow) {
    dispOre = SlotOre(m, curHour);
    dispLvl = SlotLevel(m, curHour);
    std::snprintf(slotBuf, sizeof(slotBuf), "NOW %02uh", static_cast<unsigned>(curHour));
  } else {
    uint32_t sumOre = 0;
    uint32_t sumLvl = 0;
    uint32_t validCnt = 0;
    for (uint8_t h = 0; h < 24u; ++h) {
      const uint16_t ore = SlotOre(m, static_cast<uint8_t>(24u + h));
      if (ore != kUnavailableU16) {
        sumOre += ore;
        sumLvl += SlotLevel(m, static_cast<uint8_t>(24u + h));
        ++validCnt;
      }
    }
    if (validCnt > 0u) {
      dispOre = static_cast<uint16_t>((sumOre + validCnt / 2u) / validCnt);
      dispLvl = static_cast<uint8_t>(std::min<uint32_t>(3u, (sumLvl + validCnt / 2u) / validCnt));
      std::snprintf(slotBuf, sizeof(slotBuf), "TMR AVG");
    } else {
      std::snprintf(slotBuf, sizeof(slotBuf), "TMR");
    }
  }

  char priceBuf[24];
  FormatPriceKr(dispOre, priceBuf, sizeof(priceBuf));
  const LevelStyle& st = StyleForLevel(dispLvl);

  DrawTextLeft(11, 3, 33, clipArea, &jetbrains_mono_bold_20, st.fg, priceBuf);
  DrawTextRight(159, 3, 33, clipArea, &jetbrains_mono_14, BentoUi::kMuted, slotBuf);
  DrawPillBox({165, 7, 230, 29}, clipArea, st.bg, st.border, 6, st.fg, st.label);
}

__attribute__((optimize("Os"))) void Electricity::DrawSparklineCard(const PowerMeter& m, const lv_area_t* clipArea) const {
  DrawFilledRect({4, 37, 235, 155}, clipArea, BentoUi::kSurface, 10, 1, BentoUi::kBorder);

  DrawTextLeft(12,
               41,
               55,
               clipArea,
               &jetbrains_mono_14,
               viewingTomorrow ? BentoUi::kIndigo : BentoUi::kCyan,
               viewingTomorrow ? "< TOMORROW" : "TODAY");

  const uint8_t baseV = viewingTomorrow ? 24u : 0u;
  uint16_t dayMinOre = kUnavailableU16;
  uint16_t dayMaxOre = 0u;
  uint8_t validCount = 0u;

  for (uint8_t h = 0; h < 24u; ++h) {
    const uint16_t ore = SlotOre(m, static_cast<uint8_t>(baseV + h));
    if (ore != kUnavailableU16) {
      if (validCount == 0u || ore < dayMinOre) {
        dayMinOre = ore;
      }
      if (ore > dayMaxOre) {
        dayMaxOre = ore;
      }
      ++validCount;
    }
  }

  if (viewingTomorrow && validCount == 0u) {
    DrawTextCenter({12, 82, 227, 98}, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "Not published yet");
    DrawTextCenter({12, 104, 227, 120}, clipArea, &jetbrains_mono_14, GameMenu::kColorDim, "Nord Pool ~13:00");
    return;
  }

  if (validCount > 0u) {
    char rangeBuf[32];
    std::snprintf(rangeBuf,
                  sizeof(rangeBuf),
                  "%u.%02u-%u.%02u",
                  static_cast<unsigned>(dayMinOre / 100u),
                  static_cast<unsigned>(dayMinOre % 100u),
                  static_cast<unsigned>(dayMaxOre / 100u),
                  static_cast<unsigned>(dayMaxOre % 100u));
    DrawTextRight(228, 41, 55, clipArea, &jetbrains_mono_14, BentoUi::kMuted, rangeBuf);
  }

  const uint32_t scaleMax = std::max<uint32_t>(dayMaxOre, 150u);
  constexpr lv_coord_t kBarBottom = 136;

  for (uint8_t h = 0; h < 24u; ++h) {
    const lv_coord_t bx = static_cast<lv_coord_t>(12 + h * 9);
    const bool isSelected = (selectedHour == static_cast<int8_t>(h));
    if (isSelected) {
      DrawFilledRect(
        {static_cast<lv_coord_t>(bx + 3), 58, static_cast<lv_coord_t>(bx + 3), kBarBottom}, clipArea, BentoUi::kBorder, 0);
    }

    const uint16_t ore = SlotOre(m, static_cast<uint8_t>(baseV + h));
    if (ore == kUnavailableU16) {
      DrawFilledRect({bx, static_cast<lv_coord_t>(kBarBottom - 1), static_cast<lv_coord_t>(bx + 6), kBarBottom},
                     clipArea,
                     GameMenu::kColorDim,
                     0);
      continue;
    }

    const auto bh = static_cast<lv_coord_t>(
      std::clamp<uint32_t>((static_cast<uint32_t>(ore) * 74u + scaleMax / 2u) / scaleMax, 3u, 74u));
    const auto barTop = static_cast<lv_coord_t>(kBarBottom - bh);

    const LevelStyle& st = StyleForLevel(SlotLevel(m, static_cast<uint8_t>(baseV + h)));
    const bool isPast = (!viewingTomorrow && h < curHour);
    const lv_color_t barCol = isPast ? st.dim : st.fg;

    DrawFilledRect({bx, barTop, static_cast<lv_coord_t>(bx + 6), kBarBottom},
                   clipArea,
                   barCol,
                   2,
                   isSelected ? 1 : 0,
                   LV_COLOR_WHITE);

    if (!viewingTomorrow && h == curHour) {
      DrawFilledRect({static_cast<lv_coord_t>(bx + 1),
                      static_cast<lv_coord_t>(barTop - 6),
                      static_cast<lv_coord_t>(bx + 4),
                      static_cast<lv_coord_t>(barTop - 3)},
                     clipArea,
                     LV_COLOR_WHITE,
                     LV_RADIUS_CIRCLE);
    }
  }

  static constexpr uint8_t kAxisHours[5] = {0, 6, 12, 18, 23};
  static constexpr const char* kAxisLabels[5] = {"00", "06", "12", "18", "23"};
  for (uint8_t i = 0; i < 5u; ++i) {
    const lv_coord_t bx = static_cast<lv_coord_t>(12 + kAxisHours[i] * 9);
    DrawTextCenter({static_cast<lv_coord_t>(bx - 6), 139, static_cast<lv_coord_t>(bx + 12), 153},
                   clipArea,
                   &jetbrains_mono_14,
                   BentoUi::kMuted,
                   kAxisLabels[i]);
  }
}

__attribute__((optimize("Os"))) void Electricity::DrawBestWindowCard(const PowerMeter& m, const lv_area_t* clipArea) const {
  DrawFilledRect({4, 159, 235, 192}, clipArea, BentoUi::kGreenBg, 8, 1, BentoUi::kGreen);

  const uint8_t startIdx = static_cast<uint8_t>(dayBaseOffset + curHour);
  uint32_t bestSum3 = 0xFFFFFFFFu;
  int best3Idx = -1;

  for (uint8_t s = startIdx; s <= 45u; ++s) {
    const uint16_t p0 = m.pricesOre[s];
    const uint16_t p1 = m.pricesOre[s + 1u];
    const uint16_t p2 = m.pricesOre[s + 2u];
    if (p0 != kUnavailableU16 && p1 != kUnavailableU16 && p2 != kUnavailableU16) {
      const uint32_t sum = static_cast<uint32_t>(p0) + p1 + p2;
      if (sum < bestSum3) {
        bestSum3 = sum;
        best3Idx = static_cast<int>(s);
      }
    }
  }

  char leftBuf[32];
  char rightBuf[24];
  lv_color_t rightCol = LV_COLOR_WHITE;

  if (best3Idx >= 0) {
    const unsigned h0 = static_cast<unsigned>(best3Idx % 24);
    const unsigned h1 = (h0 + 3u) % 24u;
    std::snprintf(leftBuf, sizeof(leftBuf), "BEST 3H %02u-%02uh", h0, h1);
    FormatPriceKr(static_cast<uint16_t>((bestSum3 + 1u) / 3u), rightBuf, sizeof(rightBuf));
  } else {
    uint16_t best1Ore = kUnavailableU16;
    int best1Idx = -1;
    for (uint8_t s = startIdx; s < 48u; ++s) {
      if (m.pricesOre[s] != kUnavailableU16 && (best1Idx < 0 || m.pricesOre[s] < best1Ore)) {
        best1Ore = m.pricesOre[s];
        best1Idx = static_cast<int>(s);
      }
    }
    if (best1Idx >= 0) {
      const unsigned h0 = static_cast<unsigned>(best1Idx % 24);
      const unsigned h1 = (h0 + 1u) % 24u;
      std::snprintf(leftBuf, sizeof(leftBuf), "BEST 1H %02u-%02uh", h0, h1);
      FormatPriceKr(best1Ore, rightBuf, sizeof(rightBuf));
    } else {
      std::snprintf(leftBuf, sizeof(leftBuf), "BEST 3H --");
      FormatPriceKr(kUnavailableU16, rightBuf, sizeof(rightBuf));
      rightCol = BentoUi::kMuted;
    }
  }

  DrawTextLeft(11, 159, 192, clipArea, &jetbrains_mono_14, BentoUi::kGreen, leftBuf);
  DrawTextRight(228, 159, 192, clipArea, &jetbrains_mono_14, rightCol, rightBuf);
}

__attribute__((optimize("Os"))) void Electricity::DrawMonthlyCard(const PowerMeter& m, const lv_area_t* clipArea) const {
  char kwhBuf[16];
  char krBuf[16];
  char pkBuf[16];

  if (m.monthKwh == kUnavailableU16) {
    std::snprintf(kwhBuf, sizeof(kwhBuf), "--");
  } else {
    std::snprintf(kwhBuf, sizeof(kwhBuf), "%u", static_cast<unsigned>(m.monthKwh));
  }

  if (m.monthCostKr == kUnavailableU16) {
    std::snprintf(krBuf, sizeof(krBuf), "--");
  } else {
    std::snprintf(krBuf, sizeof(krBuf), "%u", static_cast<unsigned>(m.monthCostKr));
  }

  if (m.peakHourCentiKwh == kUnavailableU16) {
    std::snprintf(pkBuf, sizeof(pkBuf), "--");
  } else {
    std::snprintf(pkBuf,
                  sizeof(pkBuf),
                  "%u.%02u",
                  static_cast<unsigned>(m.peakHourCentiKwh / 100u),
                  static_cast<unsigned>(m.peakHourCentiKwh % 100u));
  }

  if (file.hdr.meterCount >= 2u) {
    DrawFilledRect({4, 196, 235, 236}, clipArea, BentoUi::kIndigoBg, 8, 1, BentoUi::kIndigo);
    char hdrBuf[28];
    std::snprintf(hdrBuf, sizeof(hdrBuf), "METER %u/2 (TAP)", static_cast<unsigned>(activeMeter + 1u));
    DrawTextCenter({8, 199, 231, 214}, clipArea, &jetbrains_mono_14, BentoUi::kIndigo, hdrBuf);

    char sumBuf[48];
    std::snprintf(sumBuf, sizeof(sumBuf), "%skWh %skr Pk%s", kwhBuf, krBuf, pkBuf);
    DrawTextCenter({8, 216, 231, 233}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, sumBuf);
    return;
  }

  DrawFilledRect({4, 196, 235, 236}, clipArea, BentoUi::kSurface, 8, 1, BentoUi::kBorder);
  DrawFilledRect({80, 202, 80, 230}, clipArea, BentoUi::kBorder, 0);
  DrawFilledRect({158, 202, 158, 230}, clipArea, BentoUi::kBorder, 0);

  DrawTextCenter({5, 199, 79, 214}, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "KWH");
  DrawTextCenter({5, 216, 79, 233}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, kwhBuf);

  DrawTextCenter({81, 199, 157, 214}, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "KR");
  DrawTextCenter({81, 216, 157, 233}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, krBuf);

  DrawTextCenter({159, 199, 234, 214}, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "PK");
  DrawTextCenter({159, 216, 234, 233}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, pkBuf);
}

__attribute__((optimize("Os"))) lv_design_res_t Electricity::OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode) {
  if (mode != LV_DESIGN_DRAW_MAIN) {
    return LV_DESIGN_RES_OK;
  }

  DrawFilledRect({0, 0, 239, 239}, clipArea, BentoUi::kScreenBg, 0);

  if (!dataActive) {
    DrawEmptyState(clipArea);
    return LV_DESIGN_RES_OK;
  }

  const PowerMeter& m = file.meters[activeMeter < 2u ? activeMeter : 0u];
  DrawTopPriceBar(m, clipArea);
  DrawSparklineCard(m, clipArea);
  DrawBestWindowCard(m, clipArea);
  DrawMonthlyCard(m, clipArea);
  return LV_DESIGN_RES_OK;
}
