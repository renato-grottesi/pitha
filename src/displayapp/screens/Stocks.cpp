#include "displayapp/screens/Stocks.h"
#include "components/calendar/CalendarController.h"
#include "displayapp/screens/BentoUi.h"
#include "displayapp/screens/GameMenu.h"

#include <cstdio>
#include <cstring>

using namespace Pinetime::Applications::Screens;
using CalCtrl = Pinetime::Controllers::CalendarController;

static_assert(sizeof(Stocks) <= 320, "Stocks must stay lean on FreeRTOS heap");

namespace {
  using GameMenu::DrawFilledRect;
  using GameMenu::DrawPillBox;
  using GameMenu::DrawTextCenter;
  using GameMenu::DrawTextLeft;
  using GameMenu::DrawTextRight;

  __attribute__((optimize("Os"))) void FormatPriceCompact(uint32_t priceCents, char* out, size_t cap) {
    if (priceCents == Stocks::kUnavailablePrice) {
      std::snprintf(out, cap, "--");
    } else if (priceCents < 10000u) {
      const unsigned tenths = static_cast<unsigned>((priceCents + 5u) / 10u);
      std::snprintf(out, cap, "%u.%u", tenths / 10u, tenths % 10u);
    } else {
      const unsigned dollars = static_cast<unsigned>((priceCents + 50u) / 100u);
      std::snprintf(out, cap, "%u", dollars);
    }
  }

  __attribute__((optimize("Os"))) void FormatPriceExact(uint32_t priceCents, char* out, size_t cap) {
    if (priceCents == Stocks::kUnavailablePrice) {
      std::snprintf(out, cap, "$--");
    } else {
      std::snprintf(out,
                    cap,
                    "$%lu.%02lu",
                    static_cast<unsigned long>(priceCents / 100u),
                    static_cast<unsigned long>(priceCents % 100u));
    }
  }

  __attribute__((optimize("Os"))) void FormatPctCompact(int16_t pctTenths, char* out, size_t cap, lv_color_t& col) {
    if (pctTenths == Stocks::kUnavailablePct) {
      col = BentoUi::kMuted;
      std::snprintf(out, cap, "--");
      return;
    }
    if (pctTenths > 0) {
      col = BentoUi::kGreen;
    } else if (pctTenths < 0) {
      col = BentoUi::kCoral;
    } else {
      col = BentoUi::kMuted;
    }
    const uint32_t absT = static_cast<uint32_t>(pctTenths < 0 ? -static_cast<int32_t>(pctTenths) : static_cast<int32_t>(pctTenths));
    if (absT < 1000u) {
      std::snprintf(out, cap, "%lu.%lu", static_cast<unsigned long>(absT / 10u), static_cast<unsigned long>(absT % 10u));
    } else {
      std::snprintf(out, cap, "%lu", static_cast<unsigned long>((absT + 5u) / 10u));
    }
  }

  __attribute__((optimize("Os"))) lv_design_res_t DesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* screen = static_cast<Stocks*>(obj->user_data);
    if (screen == nullptr) {
      return LV_DESIGN_RES_OK;
    }
    return screen->OnDesign(clipArea, mode);
  }

  __attribute__((optimize("Os"))) void EventCallback(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<Stocks*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }
}

__attribute__((optimize("Os"))) Stocks::Stocks(Controllers::FS& filesystem,
                                               Controllers::DateTime& dateTimeController,
                                               Controllers::MotorController& motorController)
  : filesystem {filesystem},
    dateTimeController {dateTimeController},
    motorController {motorController} {

  lastSeenMinute = dateTimeController.Minutes();
  LoadFromFlash();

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

__attribute__((optimize("Os"))) Stocks::~Stocks() {
  if (taskRefresh != nullptr) {
    lv_task_del(taskRefresh);
  }
  lv_obj_clean(lv_scr_act());
}

__attribute__((optimize("Os"))) void Stocks::LoadFromFlash() {
  StockFile candidate {};
  if (GameMenu::LoadFile(filesystem, kStocksPath, &candidate, sizeof(candidate)) &&
      candidate.hdr.magic == kStocksMagic && candidate.hdr.version == kStocksVersion &&
      candidate.hdr.count >= 1u && candidate.hdr.count <= kMaxStocks) {
    const uint32_t crc = CalCtrl::Crc32Update(
      0u, reinterpret_cast<const uint8_t*>(candidate.entries), sizeof(candidate.entries));
    if (crc == candidate.hdr.payloadCrc32) {
      for (uint8_t i = 0; i < kMaxStocks; ++i) {
        candidate.entries[i].shortName[sizeof(candidate.entries[i].shortName) - 1u] = '\0';
        candidate.entries[i].fullName[sizeof(candidate.entries[i].fullName) - 1u] = '\0';
      }
      file = candidate;
      fileValid = true;
      if (selectedRow >= static_cast<int8_t>(file.hdr.count)) {
        selectedRow = -1;
      }
      return;
    }
  }
  if (!fileValid) {
    file = {};
  }
}

__attribute__((optimize("Os"))) void Stocks::Refresh() {
  const uint8_t curMin = dateTimeController.Minutes();
  if (curMin != lastSeenMinute) {
    lastSeenMinute = curMin;
    emptyRetryTicks = 0;
    LoadFromFlash();
    if (canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
  } else if (!fileValid && ++emptyRetryTicks >= 10u) {
    emptyRetryTicks = 0;
    LoadFromFlash();
    if (fileValid && canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
  }
}

__attribute__((optimize("Os"))) void Stocks::OnEvent(lv_obj_t* /*obj*/, lv_event_t event) {
  if (event != LV_EVENT_CLICKED || !fileValid) {
    return;
  }
  lv_indev_t* indev = lv_indev_get_act();
  lv_point_t pt {};
  if (indev != nullptr) {
    lv_indev_get_point(indev, &pt);
  }

  if (pt.y <= 30) {
    if (selectedRow != -1) {
      selectedRow = -1;
      if (canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
    }
  } else if (pt.y >= 50 && pt.y <= 237) {
    const auto row = static_cast<int8_t>((pt.y - 50) / 37);
    if (row >= 0 && row < static_cast<int8_t>(file.hdr.count)) {
      selectedRow = (selectedRow == row) ? -1 : row;
      motorController.RunUiHaptic(12);
      if (canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
    }
  }
}

__attribute__((optimize("Os"))) void Stocks::DrawEmptyState(const lv_area_t* clipArea) const {
  DrawFilledRect({4, 2, 235, 29}, clipArea, BentoUi::kBarBg, 8, 1, BentoUi::kBarBorder);
  DrawTextLeft(10, 2, 29, clipArea, &jetbrains_mono_14, BentoUi::kCyan, "STOCKS");
  DrawPillBox({174, 6, 230, 25}, clipArea, BentoUi::kSurface2, BentoUi::kBorder, 6, BentoUi::kMuted, "WAIT");

  DrawFilledRect({4, 33, 235, 236}, clipArea, BentoUi::kSurface, 10, 1, BentoUi::kBorder);
  DrawTextCenter({8, 104, 231, 132}, clipArea, &jetbrains_mono_bold_20, LV_COLOR_WHITE, "No stock data");
  DrawTextCenter({8, 138, 231, 160}, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "Connect Home Assistant");
}

__attribute__((optimize("Os"))) void Stocks::DrawTopBar(const lv_area_t* clipArea) const {
  DrawFilledRect({4, 2, 235, 29}, clipArea, BentoUi::kBarBg, 8, 1, BentoUi::kBarBorder);

  if (selectedRow >= 0 && selectedRow < static_cast<int8_t>(file.hdr.count)) {
    const StockEntry& entry = file.entries[selectedRow];
    const char* title = (entry.fullName[0] != '\0') ? entry.fullName : entry.shortName;
    char priceBuf[24];
    FormatPriceExact(entry.priceCents, priceBuf, sizeof(priceBuf));
    DrawTextLeft(10, 2, 29, clipArea, &jetbrains_mono_14, BentoUi::kCyan, title);
    DrawTextRight(229, 2, 29, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, priceBuf);
    return;
  }

  DrawTextLeft(10, 2, 29, clipArea, &jetbrains_mono_14, BentoUi::kCyan, "STOCKS");
  DrawTextCenter({82, 2, 162, 29}, clipArea, &jetbrains_mono_14, GameMenu::kColorDim, "USD %");

  char dateBuf[16];
  if (file.hdr.updatedEpoch > 0u) {
    uint16_t y = 0;
    uint8_t m = 0;
    uint8_t d = 0;
    CalCtrl::CivilFromDays(file.hdr.updatedEpoch / 86400u, y, m, d);
    std::snprintf(dateBuf, sizeof(dateBuf), "%02u/%02u", static_cast<unsigned>(d), static_cast<unsigned>(m));
  } else {
    std::snprintf(dateBuf, sizeof(dateBuf), "--/--");
  }
  DrawTextRight(229, 2, 29, clipArea, &jetbrains_mono_14, BentoUi::kMuted, dateBuf);
}

__attribute__((optimize("Os"))) void Stocks::DrawTable(const lv_area_t* clipArea) const {
  DrawTextLeft(6, 32, 48, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "NAME");
  DrawTextRight(80, 32, 48, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "$");
  DrawTextRight(119, 32, 48, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "1D");
  DrawTextRight(157, 32, 48, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "7D");
  DrawTextRight(195, 32, 48, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "30D");
  DrawTextRight(234, 32, 48, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "1Y");

  static constexpr lv_coord_t kPctRightX[4] = {119, 157, 195, 234};

  for (uint8_t i = 0; i < file.hdr.count && i < kMaxStocks; ++i) {
    const StockEntry& entry = file.entries[i];
    const lv_coord_t y1 = static_cast<lv_coord_t>(50 + i * 37);
    const lv_coord_t y2 = static_cast<lv_coord_t>(y1 + 34);
    const bool isSelected = (selectedRow == static_cast<int8_t>(i));
    const lv_color_t rowBg = (i % 2u == 0u) ? BentoUi::kSurface : BentoUi::kBarBg;
    const lv_color_t rowBorder = isSelected ? BentoUi::kCyan : BentoUi::kBarBorder;

    DrawFilledRect({2, y1, 237, y2}, clipArea, rowBg, 6, 1, rowBorder);

    char symBuf[5];
    std::strncpy(symBuf, entry.shortName, 4u);
    symBuf[4] = '\0';
    DrawTextLeft(6, y1, y2, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, symBuf);

    char priceBuf[16];
    FormatPriceCompact(entry.priceCents, priceBuf, sizeof(priceBuf));
    DrawTextRight(80, y1, y2, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, priceBuf);

    for (uint8_t c = 0; c < 4u; ++c) {
      char pctBuf[16];
      lv_color_t col = BentoUi::kMuted;
      FormatPctCompact(entry.pctTenths[c], pctBuf, sizeof(pctBuf), col);
      DrawTextRight(kPctRightX[c], y1, y2, clipArea, &jetbrains_mono_14, col, pctBuf);
    }
  }
}

__attribute__((optimize("Os"))) lv_design_res_t Stocks::OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode) {
  if (mode != LV_DESIGN_DRAW_MAIN) {
    return LV_DESIGN_RES_OK;
  }

  DrawFilledRect({0, 0, 239, 239}, clipArea, BentoUi::kScreenBg, 0);

  if (!fileValid) {
    DrawEmptyState(clipArea);
    return LV_DESIGN_RES_OK;
  }

  DrawTopBar(clipArea);
  DrawTable(clipArea);
  return LV_DESIGN_RES_OK;
}
