#include "displayapp/screens/UvIndex.h"
#include "components/calendar/CalendarController.h"
#include "displayapp/screens/BentoUi.h"
#include "displayapp/screens/GameMenu.h"

#include <algorithm>
#include <cstdio>

using namespace Pinetime::Applications::Screens;
using CalCtrl = Pinetime::Controllers::CalendarController;

static_assert(sizeof(UvIndex) <= 256, "UvIndex must stay lean on FreeRTOS heap");

namespace {
  using GameMenu::DrawEmptyDataScreen;
  using GameMenu::DrawFilledRect;
  using GameMenu::DrawHistogram24Card;
  using GameMenu::DrawPillBox;
  using GameMenu::DrawTextCenter;
  using GameMenu::DrawTextLeft;
  using GameMenu::DrawTextRight;
  using LevelStyle = GameMenu::HistogramLevelStyle;

  constexpr LevelStyle kUvStyles[5] = {
    {BentoUi::kGreen, BentoUi::kGreenBg, BentoUi::kGreen, LV_COLOR_MAKE(0x15, 0x54, 0x3D), "LOW"},
    {BentoUi::kAmber, BentoUi::kAmberBg, BentoUi::kAmber, LV_COLOR_MAKE(0x62, 0x42, 0x0E), "MOD"},
    {BentoUi::kCoral, BentoUi::kCoralBg, BentoUi::kCoral, LV_COLOR_MAKE(0x64, 0x2D, 0x35), "HIGH"},
    {BentoUi::kIndigo, BentoUi::kIndigoBg, BentoUi::kIndigo, LV_COLOR_MAKE(0x36, 0x3B, 0x6E), "EXTR"},
    {BentoUi::kMuted, BentoUi::kSurface2, BentoUi::kBorder, LV_COLOR_MAKE(0x3B, 0x40, 0x4A), "WAIT"},
  };

  __attribute__((optimize("Os"))) const LevelStyle& StyleForUv(uint8_t tenths) {
    const uint8_t lvl = UvIndex::ClassifyUvLevel(tenths);
    return (lvl < 4u) ? kUvStyles[lvl] : kUvStyles[4];
  }

  __attribute__((optimize("Os"))) void FormatUvShort(uint8_t tenths, char* out, size_t cap) {
    if (tenths == UvIndex::kUnavailableU8) {
      std::snprintf(out, cap, "--");
    } else {
      std::snprintf(out, cap, "%u.%u", static_cast<unsigned>(tenths / 10u), static_cast<unsigned>(tenths % 10u));
    }
  }

  __attribute__((optimize("Os"))) void FormatUvLabel(uint8_t tenths, char* out, size_t cap) {
    if (tenths == UvIndex::kUnavailableU8) {
      std::snprintf(out, cap, "UV --");
    } else {
      std::snprintf(out, cap, "UV %u.%u", static_cast<unsigned>(tenths / 10u), static_cast<unsigned>(tenths % 10u));
    }
  }

  __attribute__((optimize("Os"))) lv_design_res_t DesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* screen = static_cast<UvIndex*>(obj->user_data);
    if (screen == nullptr) {
      return LV_DESIGN_RES_OK;
    }
    return screen->OnDesign(clipArea, mode);
  }

  __attribute__((optimize("Os"))) void EventCallback(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<UvIndex*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }
}

__attribute__((optimize("Os"))) uint8_t UvIndex::ClassifyUvLevel(uint8_t tenths) {
  if (tenths == kUnavailableU8) {
    return 4u;
  }
  if (tenths < 30u) {
    return 0u; // 0.0 - 2.9 LOW
  }
  if (tenths < 60u) {
    return 1u; // 3.0 - 5.9 MODERATE
  }
  if (tenths < 80u) {
    return 2u; // 6.0 - 7.9 HIGH
  }
  return 3u; // 8.0+ VERY HIGH / EXTREME
}

__attribute__((optimize("Os"))) UvIndex::UvIndex(Controllers::FS& filesystem,
                                                 Controllers::DateTime& dateTimeController)
  : filesystem {filesystem},
    dateTimeController {dateTimeController} {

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

__attribute__((optimize("Os"))) UvIndex::~UvIndex() {
  if (taskRefresh != nullptr) {
    lv_task_del(taskRefresh);
  }
  lv_obj_clean(lv_scr_act());
}

__attribute__((optimize("Os"))) void UvIndex::LoadFromFlash() {
  UvFile candidate {};
  if (GameMenu::LoadFile(filesystem, kUvPath, &candidate, sizeof(candidate)) &&
      candidate.hdr.magic == kUvMagic && candidate.hdr.version == kUvVersion) {
    const uint32_t crc = CalCtrl::Crc32Update(
      0u, reinterpret_cast<const uint8_t*>(&candidate.data), sizeof(candidate.data));
    if (crc == candidate.hdr.payloadCrc32) {
      file = candidate;
      fileValid = true;
      return;
    }
  }
  if (!fileValid) {
    file = {};
  }
}

__attribute__((optimize("Os"))) void UvIndex::UpdateDayWindow() {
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

__attribute__((optimize("Os"))) uint8_t UvIndex::SlotUv(uint8_t vIdx) const {
  const uint8_t rawIdx = static_cast<uint8_t>(dayBaseOffset + vIdx);
  return (rawIdx < 48u) ? file.data.uvTenths[rawIdx] : kUnavailableU8;
}

__attribute__((optimize("Os"))) uint8_t UvIndex::SlotClear(uint8_t vIdx) const {
  const uint8_t rawIdx = static_cast<uint8_t>(dayBaseOffset + vIdx);
  return (rawIdx < 48u) ? file.data.clearTenths[rawIdx] : kUnavailableU8;
}

__attribute__((optimize("Os"))) void UvIndex::Refresh() {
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

__attribute__((optimize("Os"))) bool UvIndex::ScrubSparkline(lv_coord_t x, lv_coord_t y) {
  if (!dataActive) {
    return false;
  }
  if (GameMenu::ScrubHistogramHour(x, y, selectedHour) && canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
  return y >= 40 && y <= 155;
}

__attribute__((optimize("Os"))) bool UvIndex::OnTouchEvent(TouchEvents event) {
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

__attribute__((optimize("Os"))) bool UvIndex::OnTouchEvent(uint16_t x, uint16_t y) {
  if (!swipeActive) {
    ScrubSparkline(static_cast<lv_coord_t>(x), static_cast<lv_coord_t>(y));
  }
  return false;
}

__attribute__((optimize("Os"))) void UvIndex::OnEvent(lv_obj_t* /*obj*/, lv_event_t event) {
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
  }
}

__attribute__((optimize("Os"))) void UvIndex::DrawTopBar(const lv_area_t* clipArea) const {
  DrawFilledRect({4, 3, 235, 33}, clipArea, BentoUi::kBarBg, 8, 1, BentoUi::kBarBorder);

  uint8_t dispUv = kUnavailableU8;
  char slotBuf[24];

  if (selectedHour >= 0) {
    const auto vIdx = static_cast<uint8_t>((viewingTomorrow ? 24 : 0) + selectedHour);
    dispUv = SlotUv(vIdx);
    std::snprintf(slotBuf, sizeof(slotBuf), "%02u:00", static_cast<unsigned>(selectedHour));
  } else if (!viewingTomorrow) {
    dispUv = SlotUv(curHour);
    std::snprintf(slotBuf, sizeof(slotBuf), "NOW %02uh", static_cast<unsigned>(curHour));
  } else {
    for (uint8_t h = 0; h < 24u; ++h) {
      const uint8_t u = SlotUv(static_cast<uint8_t>(24u + h));
      if (u != kUnavailableU8 && (dispUv == kUnavailableU8 || u > dispUv)) {
        dispUv = u;
      }
    }
    std::snprintf(slotBuf, sizeof(slotBuf), "TMR PK");
  }

  char uvBuf[20];
  FormatUvLabel(dispUv, uvBuf, sizeof(uvBuf));
  const LevelStyle& st = StyleForUv(dispUv);

  DrawTextLeft(11, 3, 33, clipArea, &jetbrains_mono_bold_20, st.fg, uvBuf);
  DrawTextRight(159, 3, 33, clipArea, &jetbrains_mono_14, BentoUi::kMuted, slotBuf);
  DrawPillBox({165, 7, 230, 29}, clipArea, st.bg, st.border, 6, st.fg, st.label);
}

__attribute__((optimize("Os"))) void UvIndex::DrawSparklineCard(const lv_area_t* clipArea) const {
  const uint8_t baseV = viewingTomorrow ? 24u : 0u;
  uint16_t values[24];
  uint8_t levels[24];
  uint8_t dayPeak = kUnavailableU8;

  for (uint8_t h = 0; h < 24u; ++h) {
    const uint8_t u = SlotUv(static_cast<uint8_t>(baseV + h));
    values[h] = (u == kUnavailableU8) ? 0xFFFFu : static_cast<uint16_t>(u);
    levels[h] = ClassifyUvLevel(u);
    if (u != kUnavailableU8 && (dayPeak == kUnavailableU8 || u > dayPeak)) {
      dayPeak = u;
    }
  }

  char peakBuf[20] = "";
  if (dayPeak != kUnavailableU8) {
    std::snprintf(peakBuf,
                  sizeof(peakBuf),
                  "PK %u.%u",
                  static_cast<unsigned>(dayPeak / 10u),
                  static_cast<unsigned>(dayPeak % 10u));
  }

  DrawHistogram24Card(clipArea,
                      viewingTomorrow,
                      curHour,
                      selectedHour,
                      values,
                      levels,
                      0xFFFFu,
                      60u, // UV 6.0 minimum full-scale so low winter UV stays honestly small
                      kUvStyles,
                      peakBuf,
                      "Sync overnight");
}

__attribute__((optimize("Os"))) void UvIndex::DrawProtectionCard(const lv_area_t* clipArea) const {
  const uint8_t baseV = viewingTomorrow ? 24u : 0u;
  const uint8_t startH = viewingTomorrow ? 0u : curHour;

  int firstHigh = -1;
  int lastHigh = -1;
  uint8_t maxUv = kUnavailableU8;

  for (uint8_t h = startH; h < 24u; ++h) {
    const uint8_t u = SlotUv(static_cast<uint8_t>(baseV + h));
    if (u == kUnavailableU8) {
      continue;
    }
    if (maxUv == kUnavailableU8 || u > maxUv) {
      maxUv = u;
    }
    if (u >= kAlertThresholdTenths) {
      if (firstHigh < 0) {
        firstHigh = static_cast<int>(h);
      }
      lastHigh = static_cast<int>(h);
    }
  }

  char leftBuf[32];
  char rightBuf[20];
  lv_color_t cardBg = BentoUi::kGreenBg;
  lv_color_t cardFg = BentoUi::kGreen;

  if (firstHigh >= 0) {
    const bool isHigh6 = (maxUv != kUnavailableU8 && maxUv >= 60u);
    cardBg = isHigh6 ? BentoUi::kCoralBg : BentoUi::kAmberBg;
    cardFg = isHigh6 ? BentoUi::kCoral : BentoUi::kAmber;
    const unsigned h0 = static_cast<unsigned>(firstHigh);
    const unsigned h1 = (static_cast<unsigned>(lastHigh) + 1u) % 24u;
    std::snprintf(leftBuf, sizeof(leftBuf), "SUN %02u-%02uh", h0, h1);
    std::snprintf(rightBuf,
                  sizeof(rightBuf),
                  "PK %u.%u",
                  static_cast<unsigned>(maxUv / 10u),
                  static_cast<unsigned>(maxUv % 10u));
  } else {
    std::snprintf(leftBuf, sizeof(leftBuf), "SAFE <4.0 UV");
    if (maxUv != kUnavailableU8) {
      std::snprintf(rightBuf,
                    sizeof(rightBuf),
                    "PK %u.%u",
                    static_cast<unsigned>(maxUv / 10u),
                    static_cast<unsigned>(maxUv % 10u));
    } else {
      std::snprintf(rightBuf, sizeof(rightBuf), "--");
    }
  }

  DrawFilledRect({4, 159, 235, 192}, clipArea, cardBg, 8, 1, cardFg);
  DrawTextLeft(11, 159, 192, clipArea, &jetbrains_mono_14, cardFg, leftBuf);
  DrawTextRight(228, 159, 192, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, rightBuf);
}

__attribute__((optimize("Os"))) void UvIndex::DrawSummaryCard(const lv_area_t* clipArea) const {
  const uint8_t baseV = viewingTomorrow ? 24u : 0u;
  uint8_t dayPeak = kUnavailableU8;
  uint8_t clearPeak = kUnavailableU8;

  for (uint8_t h = 0; h < 24u; ++h) {
    const uint8_t u = SlotUv(static_cast<uint8_t>(baseV + h));
    if (u != kUnavailableU8 && (dayPeak == kUnavailableU8 || u > dayPeak)) {
      dayPeak = u;
    }
    const uint8_t c = SlotClear(static_cast<uint8_t>(baseV + h));
    if (c != kUnavailableU8 && (clearPeak == kUnavailableU8 || c > clearPeak)) {
      clearPeak = c;
    }
  }

  char nowBuf[12];
  char pkBuf[12];
  char clrBuf[12];
  FormatUvShort(SlotUv(curHour), nowBuf, sizeof(nowBuf));
  FormatUvShort(dayPeak, pkBuf, sizeof(pkBuf));
  FormatUvShort(clearPeak, clrBuf, sizeof(clrBuf));

  DrawFilledRect({4, 196, 235, 236}, clipArea, BentoUi::kSurface, 8, 1, BentoUi::kBorder);
  DrawFilledRect({80, 202, 80, 230}, clipArea, BentoUi::kBorder, 0);
  DrawFilledRect({158, 202, 158, 230}, clipArea, BentoUi::kBorder, 0);

  DrawTextCenter({5, 199, 79, 214}, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "NOW");
  DrawTextCenter({5, 216, 79, 233}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, nowBuf);

  DrawTextCenter({81, 199, 157, 214}, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "PEAK");
  DrawTextCenter({81, 216, 157, 233}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, pkBuf);

  DrawTextCenter({159, 199, 234, 214}, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "CLR");
  DrawTextCenter({159, 216, 234, 233}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, clrBuf);
}

__attribute__((optimize("Os"))) lv_design_res_t UvIndex::OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode) {
  if (mode != LV_DESIGN_DRAW_MAIN) {
    return LV_DESIGN_RES_OK;
  }

  DrawFilledRect({0, 0, 239, 239}, clipArea, BentoUi::kScreenBg, 0);

  if (!dataActive) {
    DrawEmptyDataScreen(clipArea, "UV INDEX", "No UV data");
    return LV_DESIGN_RES_OK;
  }

  DrawTopBar(clipArea);
  DrawSparklineCard(clipArea);
  DrawProtectionCard(clipArea);
  DrawSummaryCard(clipArea);
  return LV_DESIGN_RES_OK;
}
