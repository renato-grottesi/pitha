#include "displayapp/screens/Weather.h"

#include <algorithm>
#include <lvgl/lvgl.h>

#include "components/settings/Settings.h"
#include "displayapp/InfiniTimeTheme.h"
#include "displayapp/screens/WeatherSymbols.h"

using namespace Pinetime::Applications::Screens;

static_assert(sizeof(Weather) <= 512, "Weather screen must stay lean on FreeRTOS heap");

namespace {
  constexpr lv_color_t kColorRowEven = LV_COLOR_MAKE(0x1C, 0x1E, 0x24);
  constexpr lv_color_t kColorRowOdd = LV_COLOR_MAKE(0x26, 0x29, 0x32);
  constexpr lv_color_t kColorAccent = LV_COLOR_MAKE(0xFF, 0xCD, 0x00);

  lv_color_t TempColorC(int16_t tempC) {
    if (tempC <= 0) {
      return LV_COLOR_MAKE(0x4C, 0x9A, 0xFF); // Freezing blue (high contrast on dark row)
    }
    if (tempC <= 4) {
      return LV_COLOR_CYAN; // Near-freezing / ice
    }
    if (tempC >= 27) {
      return Colors::deepOrange; // Hot
    }
    if (tempC >= 18) {
      return Colors::orange; // Warm
    }
    return LV_COLOR_WHITE; // Cool / mild
  }

  int16_t FormatTemp(int16_t tempC, bool imperial) {
    if (imperial) {
      return static_cast<int16_t>((tempC * 9 + (tempC >= 0 ? 2 : -2)) / 5 + 32);
    }
    return tempC;
  }
}

Weather::Weather(Controllers::Settings& settingsController,
                 Controllers::SimpleWeatherService& weatherService,
                 Controllers::HomeAssistantService& haService)
  : settingsController {settingsController}, weatherService {weatherService}, haService {haService} {

  haService.NotifyScreenOpen(5);

  // Header bar: [icon] [cur temp]        [location]
  headerIcon = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_font(headerIcon, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, &fontawesome_weathericons);
  lv_obj_set_style_local_text_color(headerIcon, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, kColorAccent);
  lv_label_set_text_static(headerIcon, "");
  lv_obj_set_pos(headerIcon, 6, 2);

  headerTemp = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(headerTemp, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
  lv_label_set_text_static(headerTemp, "--\xC2\xB0" "C");
  lv_obj_set_pos(headerTemp, 38, 6);

  headerLocation = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(headerLocation, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, Colors::lightGray);
  lv_label_set_text_static(headerLocation, "Weather");
  lv_obj_align(headerLocation, lv_scr_act(), LV_ALIGN_IN_TOP_RIGHT, -6, 6);
  lv_obj_set_auto_realign(headerLocation, true);

  // 6 fixed hourly forecast rows (y=32..217, 31 px each)
  for (uint8_t i = 0; i < RowsPerPage; ++i) {
    lv_obj_t* row = lv_obj_create(lv_scr_act(), nullptr);
    lv_obj_set_pos(row, 4, static_cast<lv_coord_t>(32 + i * 31));
    lv_obj_set_size(row, 232, 28);
    lv_obj_set_click(row, false);
    lv_obj_set_style_local_radius(row, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 6);
    lv_obj_set_style_local_border_width(row, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 0);
    lv_obj_set_style_local_bg_color(row, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, (i % 2 == 0) ? kColorRowEven : kColorRowOdd);
    lv_obj_set_style_local_bg_opa(row, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, LV_OPA_COVER);

    lv_obj_t* timeLbl = lv_label_create(row, nullptr);
    lv_obj_set_style_local_text_color(timeLbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
    lv_label_set_text_static(timeLbl, "");
    lv_obj_align(timeLbl, row, LV_ALIGN_IN_LEFT_MID, 8, 0);

    lv_obj_t* iconLbl = lv_label_create(row, nullptr);
    lv_obj_set_style_local_text_font(iconLbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, &fontawesome_weathericons);
    lv_obj_set_style_local_text_color(iconLbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
    lv_label_set_text_static(iconLbl, "");
    lv_obj_align(iconLbl, row, LV_ALIGN_CENTER, 24, 0);

    lv_obj_t* tempLbl = lv_label_create(row, nullptr);
    lv_obj_set_style_local_text_color(tempLbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
    lv_label_set_text_static(tempLbl, "");
    lv_obj_align(tempLbl, row, LV_ALIGN_IN_RIGHT_MID, -8, 0);
    lv_obj_set_auto_realign(tempLbl, true);

    rowContainers[i] = row;
    rowTimeLabels[i] = timeLbl;
    rowIconLabels[i] = iconLbl;
    rowTempLabels[i] = tempLbl;
  }

  emptyLabel = lv_label_create(lv_scr_act(), nullptr);
  lv_label_set_align(emptyLabel, LV_LABEL_ALIGN_CENTER);
  lv_obj_set_style_local_text_color(emptyLabel, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, Colors::lightGray);
  lv_label_set_text_static(emptyLabel, "No forecast yet\nWaiting for HA");
  lv_obj_align(emptyLabel, lv_scr_act(), LV_ALIGN_CENTER, 0, 10);

  pageLabel = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(pageLabel, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, Colors::lightGray);
  lv_label_set_text_static(pageLabel, "");
  lv_obj_align(pageLabel, lv_scr_act(), LV_ALIGN_IN_BOTTOM_MID, 0, -1);
  lv_obj_set_auto_realign(pageLabel, true);

  UpdateView(true);
  taskRefresh = lv_task_create(RefreshTaskCallback, 250, LV_TASK_PRIO_MID, this);
}

Weather::~Weather() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void Weather::ChangePage(int8_t delta) {
  if (totalPages <= 1) {
    return;
  }
  int next = static_cast<int>(currentPage) + static_cast<int>(delta);
  if (next < 0) {
    next = 0;
  } else if (next >= static_cast<int>(totalPages)) {
    next = static_cast<int>(totalPages) - 1;
  }
  if (static_cast<uint8_t>(next) != currentPage) {
    currentPage = static_cast<uint8_t>(next);
    UpdateView(true);
  }
}

void Weather::UpdateView(bool force) {
  const uint32_t ver = weatherService.GetHourlyVersion();
  if (!force && ver == lastSeenVersion) {
    return;
  }
  lastSeenVersion = ver;

  const bool isImperial = (settingsController.GetWeatherFormat() == Controllers::Settings::WeatherFormat::Imperial);
  const char unit = isImperial ? 'F' : 'C';

  // Update header from current weather
  const auto optCur = weatherService.Current();
  if (optCur) {
    const int16_t curTemp = isImperial ? optCur->temperature.Fahrenheit() : optCur->temperature.Celsius();
    lv_label_set_text_static(headerIcon, Symbols::GetSymbol(optCur->iconId, weatherService.IsNight()));
    lv_label_set_text_fmt(headerTemp, "%d\xC2\xB0%c", static_cast<int>(curTemp), unit);
    lv_obj_set_style_local_text_color(headerTemp, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, TempColorC(optCur->temperature.Celsius()));
    if (optCur->location[0] != '\0') {
      lv_label_set_text_fmt(headerLocation, "%s", optCur->location.data());
    } else {
      lv_label_set_text_static(headerLocation, "Weather");
    }
  } else {
    lv_label_set_text_static(headerIcon, "");
    lv_label_set_text_fmt(headerTemp, "--\xC2\xB0%c", unit);
    lv_obj_set_style_local_text_color(headerTemp, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, Colors::lightGray);
    lv_label_set_text_static(headerLocation, "Weather");
  }

  const uint8_t count = weatherService.GetHourlyCount();
  if (count == 0) {
    totalPages = 1;
    currentPage = 0;
    for (uint8_t i = 0; i < RowsPerPage; ++i) {
      lv_obj_set_hidden(rowContainers[i], true);
    }
    lv_obj_set_hidden(emptyLabel, false);
    lv_label_set_text_static(pageLabel, "");
    return;
  }

  totalPages = static_cast<uint8_t>((count + RowsPerPage - 1) / RowsPerPage);
  if (currentPage >= totalPages) {
    currentPage = static_cast<uint8_t>(totalPages - 1);
  }

  lv_obj_set_hidden(emptyLabel, true);
  const uint8_t baseIdx = static_cast<uint8_t>(currentPage * RowsPerPage);

  for (uint8_t i = 0; i < RowsPerPage; ++i) {
    const uint8_t idx = static_cast<uint8_t>(baseIdx + i);
    if (idx >= count) {
      lv_obj_set_hidden(rowContainers[i], true);
      continue;
    }

    const auto& entry = weatherService.GetHourlyEntry(idx);
    lv_obj_set_hidden(rowContainers[i], false);
    lv_label_set_text_fmt(rowTimeLabels[i], "%02u %02u:00", static_cast<unsigned>(entry.day), static_cast<unsigned>(entry.hour));
    lv_label_set_text_static(rowIconLabels[i], Symbols::GetSymbol(entry.iconId, weatherService.IsNightAtHour(entry.hour)));
    lv_obj_align(rowIconLabels[i], rowContainers[i], LV_ALIGN_CENTER, 24, 0);

    const int16_t dispTemp = FormatTemp(entry.tempC, isImperial);
    lv_obj_set_style_local_text_color(rowTempLabels[i], LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, TempColorC(entry.tempC));
    lv_label_set_text_fmt(rowTempLabels[i], "%d\xC2\xB0%c", static_cast<int>(dispTemp), unit);
  }

  const uint8_t firstHour = static_cast<uint8_t>(baseIdx);
  const uint8_t lastHour = static_cast<uint8_t>(std::min<uint8_t>(count, baseIdx + RowsPerPage) - 1);
  lv_label_set_text_fmt(pageLabel,
                        "< +%u..%uh  %u/%u >",
                        static_cast<unsigned>(firstHour),
                        static_cast<unsigned>(lastHour),
                        static_cast<unsigned>(currentPage + 1),
                        static_cast<unsigned>(totalPages));
}

bool Weather::OnTouchEvent(uint16_t x, uint16_t /*y*/) {
  lastTapX = x;
  hasTapCoord = true;
  return false;
}

bool Weather::OnTouchEvent(TouchEvents event) {
  if (event == TouchEvents::SwipeLeft) {
    ChangePage(1);
    return true;
  }
  if (event == TouchEvents::SwipeRight) {
    ChangePage(-1);
    return true;
  }
  if (event == TouchEvents::Tap && hasTapCoord) {
    hasTapCoord = false;
    if (lastTapX >= 120) {
      ChangePage(1);
    } else {
      ChangePage(-1);
    }
    return true;
  }
  return false;
}

void Weather::Refresh() {
  UpdateView(false);
}
