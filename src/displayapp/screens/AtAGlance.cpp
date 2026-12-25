#include "displayapp/screens/AtAGlance.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include "components/alarm/AlarmController.h"
#include "components/battery/BatteryController.h"
#include "components/ble/BleController.h"
#include "components/heartrate/HeartRateController.h"
#include "components/motion/MotionController.h"
#include "components/settings/Settings.h"
#include "displayapp/DisplayApp.h"
#include "displayapp/screens/Symbols.h"
#include "displayapp/screens/WeatherSymbols.h"

using namespace Pinetime::Applications::Screens;

static_assert(sizeof(AtAGlance) <= 512, "AtAGlance must stay lean on FreeRTOS heap");

namespace {
  constexpr lv_color_t kColorBg = LV_COLOR_MAKE(0x04, 0x05, 0x08);
  constexpr lv_color_t kColorCard = LV_COLOR_MAKE(0x1A, 0x1D, 0x24);
  constexpr lv_color_t kColorCardPressed = LV_COLOR_MAKE(0x28, 0x2E, 0x3A);
  constexpr lv_color_t kColorCardBorder = LV_COLOR_MAKE(0x2E, 0x34, 0x40);
  constexpr lv_color_t kColorPillBg = LV_COLOR_MAKE(0x10, 0x28, 0x1C);
  constexpr lv_color_t kColorPillPressed = LV_COLOR_MAKE(0x1A, 0x40, 0x2D);
  constexpr lv_color_t kColorPillBorder = LV_COLOR_MAKE(0x20, 0x56, 0x34);

  constexpr lv_color_t kColorWhite = LV_COLOR_MAKE(0xF8, 0xF9, 0xFA);
  constexpr lv_color_t kColorMuted = LV_COLOR_MAKE(0x8B, 0x94, 0x9E);
  constexpr lv_color_t kColorDim = LV_COLOR_MAKE(0x45, 0x4D, 0x59);
  constexpr lv_color_t kColorBlue = LV_COLOR_MAKE(0x4A, 0x9E, 0xFF);
  constexpr lv_color_t kColorCyan = LV_COLOR_MAKE(0x52, 0xD1, 0xFF);
  constexpr lv_color_t kColorGreen = LV_COLOR_MAKE(0x2E, 0xE0, 0x76);
  constexpr lv_color_t kColorAmber = LV_COLOR_MAKE(0xFF, 0xA7, 0x26);
  constexpr lv_color_t kColorYellow = LV_COLOR_MAKE(0xFF, 0xCD, 0x00);
  constexpr lv_color_t kColorRed = LV_COLOR_MAKE(0xFF, 0x4D, 0x6D);
  constexpr lv_color_t kColorBarTrack = LV_COLOR_MAKE(0x2E, 0x34, 0x40);

  constexpr lv_area_t kAreaTopBar = {0, 0, 239, 25};
  constexpr lv_area_t kAreaWeather = {6, 28, 115, 113};
  constexpr lv_area_t kAreaSteps = {124, 28, 233, 113};
  constexpr lv_area_t kAreaHeart = {6, 122, 115, 197};
  constexpr lv_area_t kAreaHome = {124, 122, 233, 197};
  constexpr lv_area_t kAreaPill = {6, 206, 233, 233};
  constexpr lv_area_t kAreaBreathe = {6, 206, 131, 233};
  constexpr lv_area_t kAreaAlarm = {132, 206, 233, 233};

  bool PointInArea(const lv_area_t& a, lv_coord_t x, lv_coord_t y) {
    return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
  }

  AtAGlance::Region HitTest(lv_coord_t x, lv_coord_t y) {
    if (PointInArea(kAreaWeather, x, y)) {
      return AtAGlance::Region::Weather;
    }
    if (PointInArea(kAreaSteps, x, y)) {
      return AtAGlance::Region::Steps;
    }
    if (PointInArea(kAreaHeart, x, y)) {
      return AtAGlance::Region::Heart;
    }
    if (PointInArea(kAreaHome, x, y)) {
      return AtAGlance::Region::Home;
    }
    if (PointInArea(kAreaBreathe, x, y)) {
      return AtAGlance::Region::Breathe;
    }
    if (PointInArea(kAreaAlarm, x, y)) {
      return AtAGlance::Region::Alarm;
    }
    return AtAGlance::Region::None;
  }

  bool AreasIntersect(const lv_area_t& a, const lv_area_t& b) {
    return a.x1 <= b.x2 && a.x2 >= b.x1 && a.y1 <= b.y2 && a.y2 >= b.y1;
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

  void DrawTextAt(lv_coord_t x,
                  lv_coord_t y,
                  const lv_area_t* clipArea,
                  const lv_font_t* font,
                  lv_color_t color,
                  const char* txt) {
    if (txt == nullptr || txt[0] == '\0') {
      return;
    }
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.color = color;
    dsc.opa = LV_OPA_COVER;
    dsc.flag = LV_TXT_FLAG_EXPAND;
    const lv_area_t coords = {x, y, 239, 239};
    lv_draw_label(&coords, clipArea, &dsc, txt, nullptr);
  }

  lv_coord_t MeasureTextWidth(const char* txt, const lv_font_t* font) {
    if (txt == nullptr || txt[0] == '\0') {
      return 0;
    }
    return _lv_txt_get_width(txt, static_cast<uint32_t>(std::strlen(txt)), font, 0, LV_TXT_FLAG_NONE);
  }

  void TruncateWithEllipsis(char* dst, size_t dstSize, const char* src, const lv_font_t* font, lv_coord_t maxWidth) {
    if (dstSize == 0) {
      return;
    }
    if (src == nullptr || src[0] == '\0') {
      dst[0] = '\0';
      return;
    }
    std::strncpy(dst, src, dstSize - 1);
    dst[dstSize - 1] = '\0';
    if (MeasureTextWidth(dst, font) <= maxWidth) {
      return;
    }
    size_t len = std::strlen(dst);
    const size_t maxBase = (dstSize > 4) ? (dstSize - 4) : 0;
    if (len > maxBase) {
      len = maxBase;
    }
    while (len > 0) {
      while (len > 0 && (static_cast<unsigned char>(dst[len - 1]) & 0xC0U) == 0x80U) {
        --len;
      }
      if (len > 0) {
        --len;
      }
      dst[len] = '.';
      dst[len + 1] = '.';
      dst[len + 2] = '.';
      dst[len + 3] = '\0';
      if (MeasureTextWidth(dst, font) <= maxWidth) {
        return;
      }
    }
    std::strncpy(dst, "...", dstSize - 1);
    dst[dstSize - 1] = '\0';
  }

  lv_design_res_t DesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* screen = static_cast<AtAGlance*>(obj->user_data);
    if (screen == nullptr) {
      return LV_DESIGN_RES_OK;
    }
    return screen->OnDesign(clipArea, mode);
  }

  void EventCallback(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<AtAGlance*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }

  void CopyUpper(char* dst, size_t dstSize, const char* src) {
    if (dstSize == 0) {
      return;
    }
    size_t i = 0;
    while (src != nullptr && src[i] != '\0' && i + 1 < dstSize) {
      dst[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(src[i])));
      ++i;
    }
    dst[i] = '\0';
  }

  void FormatWithCommas(char* dst, size_t dstSize, uint32_t value) {
    if (value >= 1000000U) {
      std::snprintf(dst,
                    dstSize,
                    "%lu,%03lu,%03lu",
                    static_cast<unsigned long>(value / 1000000U),
                    static_cast<unsigned long>((value / 1000U) % 1000U),
                    static_cast<unsigned long>(value % 1000U));
    } else if (value >= 1000U) {
      std::snprintf(dst,
                    dstSize,
                    "%lu,%03lu",
                    static_cast<unsigned long>(value / 1000U),
                    static_cast<unsigned long>(value % 1000U));
    } else {
      std::snprintf(dst, dstSize, "%lu", static_cast<unsigned long>(value));
    }
  }

  int16_t ConvertTemp(int16_t tempC, bool imperial) {
    if (imperial) {
      return static_cast<int16_t>((tempC * 9 + (tempC >= 0 ? 2 : -2)) / 5 + 32);
    }
    return tempC;
  }

  lv_color_t WeatherTempColor(int16_t tempC) {
    if (tempC <= 0) {
      return kColorBlue;
    }
    if (tempC <= 4) {
      return kColorCyan;
    }
    if (tempC >= 27) {
      return kColorRed;
    }
    if (tempC >= 18) {
      return kColorAmber;
    }
    return kColorWhite;
  }

  lv_color_t WeatherIconColor(Pinetime::Controllers::SimpleWeatherService::Icons icon) {
    using Icons = Pinetime::Controllers::SimpleWeatherService::Icons;
    switch (icon) {
      case Icons::Sun:
      case Icons::CloudsSun:
        return kColorYellow;
      case Icons::Snow:
      case Icons::CloudShowerHeavy:
      case Icons::CloudSunRain:
        return kColorCyan;
      case Icons::Thunderstorm:
        return kColorAmber;
      default:
        return kColorWhite;
    }
  }
}

AtAGlance::AtAGlance(DisplayApp* app,
                     Controllers::DateTime& dateTimeController,
                     const Controllers::Battery& batteryController,
                     const Controllers::Ble& bleController,
                     const Controllers::AlarmController& alarmController,
                     Controllers::Settings& settingsController,
                     Controllers::HeartRateController& heartRateController,
                     Controllers::MotionController& motionController,
                     const Controllers::SimpleWeatherService* weatherService,
                     const Controllers::HomeAssistantService* haService,
                     const Controllers::BreatheController& breatheController)
  : app {app},
    dateTimeController {dateTimeController},
    batteryController {batteryController},
    bleController {bleController},
    alarmController {alarmController},
    settingsController {settingsController},
    heartRateController {heartRateController},
    motionController {motionController},
    weatherService {weatherService},
    haService {haService},
    breatheController {breatheController},
    weatherIconSym {Symbols::cloud},
    battColor {kColorGreen},
    battTextColor {kColorWhite},
    weatherIconColor {kColorDim},
    weatherTempColor {kColorMuted} {

  std::strncpy(weatherTempBuf, "--\xC2\xB0" "C", sizeof(weatherTempBuf) - 1);
  std::strncpy(weatherRangeBuf, "H:-- L:--", sizeof(weatherRangeBuf) - 1);
  std::strncpy(weatherLocBuf, "No data", sizeof(weatherLocBuf) - 1);
  std::strncpy(homeTempBuf, "--.-\xC2\xB0", sizeof(homeTempBuf) - 1);
  std::strncpy(homeLightsBuf, "0 on", sizeof(homeLightsBuf) - 1);
  std::strncpy(breatheBuf, "Breathe", sizeof(breatheBuf) - 1);

  canvasObj = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_pos(canvasObj, 0, 0);
  lv_obj_set_size(canvasObj, 240, 240);
  lv_obj_set_click(canvasObj, true);
  canvasObj->user_data = this;
  lv_obj_set_design_cb(canvasObj, DesignCallback);
  lv_obj_set_event_cb(canvasObj, EventCallback);

  UpdateAll(true);
  lv_obj_invalidate(canvasObj);

  taskRefresh = lv_task_create(RefreshTaskCallback, 250, LV_TASK_PRIO_MID, this);
}

AtAGlance::~AtAGlance() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void AtAGlance::Refresh() {
  UpdateAll(false);
}

void AtAGlance::InvalidateRegion(Region region) {
  if (canvasObj == nullptr) {
    return;
  }
  switch (region) {
    case Region::Weather:
      lv_obj_invalidate_area(canvasObj, &kAreaWeather);
      break;
    case Region::Steps:
      lv_obj_invalidate_area(canvasObj, &kAreaSteps);
      break;
    case Region::Heart:
      lv_obj_invalidate_area(canvasObj, &kAreaHeart);
      break;
    case Region::Home:
      lv_obj_invalidate_area(canvasObj, &kAreaHome);
      break;
    case Region::Breathe:
    case Region::Alarm:
      lv_obj_invalidate_area(canvasObj, &kAreaPill);
      break;
    case Region::None:
      break;
  }
}

void AtAGlance::SetPressedRegion(Region region) {
  if (pressedRegion == region) {
    return;
  }
  const Region prev = pressedRegion;
  pressedRegion = region;
  InvalidateRegion(prev);
  InvalidateRegion(region);
}

void AtAGlance::OnEvent(lv_obj_t*, lv_event_t event) {
  if (event == LV_EVENT_PRESSED) {
    lv_indev_t* indev = lv_indev_get_act();
    if (indev != nullptr) {
      lv_point_t pt {};
      lv_indev_get_point(indev, &pt);
      clickRegion = HitTest(pt.x, pt.y);
      SetPressedRegion(clickRegion);
    }
    return;
  }
  if (event == LV_EVENT_PRESS_LOST || event == LV_EVENT_RELEASED) {
    SetPressedRegion(Region::None);
    return;
  }
  if (event != LV_EVENT_CLICKED || app == nullptr) {
    return;
  }

  Region targetRegion = clickRegion;
  clickRegion = Region::None;
  SetPressedRegion(Region::None);

  lv_indev_t* indev = lv_indev_get_act();
  if (indev != nullptr) {
    lv_point_t pt {};
    lv_indev_get_point(indev, &pt);
    const Region releaseRegion = HitTest(pt.x, pt.y);
    if (releaseRegion != Region::None) {
      targetRegion = releaseRegion;
    }
  }

  Apps target = Apps::None;
  switch (targetRegion) {
    case Region::Weather:
      target = Apps::Weather;
      break;
    case Region::Steps:
      target = Apps::Steps;
      break;
    case Region::Heart:
      target = Apps::HeartRate;
      break;
    case Region::Home:
      target = Apps::HaTemperatures;
      break;
    case Region::Breathe:
      target = Apps::Breathe;
      break;
    case Region::Alarm:
      target = Apps::Alarm;
      break;
    case Region::None:
      break;
  }

  if (target != Apps::None) {
    app->PlayUiHaptic(12);
    app->StartApp(target, DisplayApp::FullRefreshDirections::Up);
  }
}

lv_design_res_t AtAGlance::OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode) {
  if (mode == LV_DESIGN_COVER_CHK) {
    return LV_DESIGN_RES_COVER;
  }
  if (mode != LV_DESIGN_DRAW_MAIN || clipArea == nullptr) {
    return LV_DESIGN_RES_OK;
  }

  const lv_area_t fullArea = {0, 0, 239, 239};
  DrawFilledRect(fullArea, clipArea, kColorBg, 0);

  // ---- Top status strip (y=0..25) ----
  if (AreasIntersect(kAreaTopBar, *clipArea)) {
    DrawTextAt(6, 5, clipArea, &jetbrains_mono_14, kColorWhite, dateBuf);

    const lv_coord_t battTextW = MeasureTextWidth(battBuf, &jetbrains_mono_14);
    const lv_coord_t battTextX = static_cast<lv_coord_t>(234 - battTextW);
    DrawTextAt(battTextX, 5, clipArea, &jetbrains_mono_14, battTextColor, battBuf);

    const lv_coord_t lineH14 = lv_font_get_line_height(&jetbrains_mono_14);
    const lv_coord_t battMidY = static_cast<lv_coord_t>(5 + lineH14 / 2);
    const lv_coord_t battBodyX = static_cast<lv_coord_t>(battTextX - 5 - 18);
    const lv_coord_t battBodyY = static_cast<lv_coord_t>(battMidY - 5);
    const lv_area_t battBodyArea = {battBodyX, battBodyY, static_cast<lv_coord_t>(battBodyX + 17), static_cast<lv_coord_t>(battBodyY + 9)};
    DrawOutlineRect(battBodyArea, clipArea, battColor, 2, 1);

    if (battFillW > 0) {
      const lv_area_t battFillArea = {static_cast<lv_coord_t>(battBodyX + 2),
                                      static_cast<lv_coord_t>(battBodyY + 2),
                                      static_cast<lv_coord_t>(battBodyX + 2 + battFillW - 1),
                                      static_cast<lv_coord_t>(battBodyY + 7)};
      DrawFilledRect(battFillArea, clipArea, battColor, 1);
    }

    const lv_area_t battNubArea = {static_cast<lv_coord_t>(battBodyX + 18),
                                   static_cast<lv_coord_t>(battBodyY + 3),
                                   static_cast<lv_coord_t>(battBodyX + 19),
                                   static_cast<lv_coord_t>(battBodyY + 6)};
    DrawFilledRect(battNubArea, clipArea, kColorMuted, 0);

    const lv_coord_t bleW = MeasureTextWidth(Symbols::bluetooth, &jetbrains_mono_bold_20);
    const lv_coord_t lineH20 = lv_font_get_line_height(&jetbrains_mono_bold_20);
    const lv_coord_t bleX = static_cast<lv_coord_t>(battBodyX - 6 - bleW);
    const lv_coord_t bleY = static_cast<lv_coord_t>(battMidY - lineH20 / 2);
    DrawTextAt(bleX, bleY, clipArea, &jetbrains_mono_bold_20, lastBleConnected ? kColorBlue : kColorDim, Symbols::bluetooth);
  }

  // ---- Weather card ----
  if (AreasIntersect(kAreaWeather, *clipArea)) {
    DrawFilledRect(kAreaWeather, clipArea, (pressedRegion == Region::Weather) ? kColorCardPressed : kColorCard, 12, 1, kColorCardBorder);
    DrawTextAt(14, 35, clipArea, &fontawesome_weathericons, weatherIconColor, weatherIconSym);
    DrawTextAt(46, 38, clipArea, &jetbrains_mono_bold_20, weatherTempColor, weatherTempBuf);
    DrawTextAt(14, 70, clipArea, &jetbrains_mono_14, kColorMuted, weatherRangeBuf);
    DrawTextAt(14, 90, clipArea, &jetbrains_mono_14, lastHasWeather ? kColorYellow : kColorDim, weatherLocBuf);
  }

  // ---- Steps card ----
  if (AreasIntersect(kAreaSteps, *clipArea)) {
    DrawFilledRect(kAreaSteps, clipArea, (pressedRegion == Region::Steps) ? kColorCardPressed : kColorCard, 12, 1, kColorCardBorder);
    DrawTextAt(132, 36, clipArea, &jetbrains_mono_bold_20, kColorCyan, Symbols::shoe);
    DrawTextAt(161, 39, clipArea, &jetbrains_mono_14, kColorMuted, "STEPS");
    DrawTextAt(132, 65, clipArea, &jetbrains_mono_bold_20, kColorWhite, stepsBuf);

    const lv_area_t trackArea = {132, 94, 225, 103};
    DrawFilledRect(trackArea, clipArea, kColorBarTrack, 5);
    const lv_coord_t fillW = static_cast<lv_coord_t>((static_cast<uint32_t>(stepsRatio) * 94U) / 1000U);
    if (fillW > 0) {
      const lv_area_t fillArea = {132, 94, static_cast<lv_coord_t>(132 + fillW - 1), 103};
      DrawFilledRect(fillArea, clipArea, stepsGoalMet ? kColorGreen : kColorCyan, (fillW >= 10) ? 5 : (fillW / 2));
    }
  }

  // ---- Heart card ----
  if (AreasIntersect(kAreaHeart, *clipArea)) {
    DrawFilledRect(kAreaHeart, clipArea, (pressedRegion == Region::Heart) ? kColorCardPressed : kColorCard, 12, 1, kColorCardBorder);
    DrawTextAt(14, 130, clipArea, &jetbrains_mono_bold_20, kColorRed, Symbols::heartBeat);
    DrawTextAt(40, 133, clipArea, &jetbrains_mono_14, kColorMuted, "HEART");
    DrawTextAt(16, 163, clipArea, &jetbrains_mono_bold_20, lastHrActive ? kColorRed : kColorMuted, heartBuf);

    const lv_coord_t hrW = MeasureTextWidth(heartBuf, &jetbrains_mono_bold_20);
    const lv_coord_t lineH20 = lv_font_get_line_height(&jetbrains_mono_bold_20);
    const lv_coord_t lineH14 = lv_font_get_line_height(&jetbrains_mono_14);
    const lv_coord_t unitY = static_cast<lv_coord_t>(163 + (lineH20 - lineH14) / 2 + 2);
    DrawTextAt(static_cast<lv_coord_t>(16 + hrW + 6), unitY, clipArea, &jetbrains_mono_14, kColorMuted, "bpm");
  }

  // ---- Home card ----
  if (AreasIntersect(kAreaHome, *clipArea)) {
    DrawFilledRect(kAreaHome, clipArea, (pressedRegion == Region::Home) ? kColorCardPressed : kColorCard, 12, 1, kColorCardBorder);
    DrawTextAt(132, 130, clipArea, &jetbrains_mono_bold_20, kColorGreen, Symbols::home);
    DrawTextAt(158, 133, clipArea, &jetbrains_mono_14, kColorMuted, "HOME");
    DrawTextAt(132, 151, clipArea, &jetbrains_mono_bold_20, lastHasIndoor ? kColorAmber : kColorDim, homeTempBuf);
    DrawTextAt(134, 173, clipArea, &jetbrains_mono_bold_20, (lastLightsOn > 0) ? kColorYellow : kColorDim, Symbols::lightbulb);
    DrawTextAt(154, 176, clipArea, &jetbrains_mono_14, (lastLightsOn > 0) ? kColorWhite : kColorMuted, homeLightsBuf);
  }

  // ---- Bottom pill: Breathe (left) & Alarm (right) ----
  if (AreasIntersect(kAreaPill, *clipArea)) {
    DrawFilledRect(kAreaPill, clipArea, kColorPillBg, 10, 1, kColorPillBorder);
    if (pressedRegion == Region::Breathe) {
      const lv_area_t hi = {kAreaBreathe.x1 + 1, kAreaBreathe.y1 + 1, kAreaBreathe.x2, kAreaBreathe.y2 - 1};
      DrawFilledRect(hi, clipArea, kColorPillPressed, 9);
    } else if (pressedRegion == Region::Alarm) {
      const lv_area_t hi = {kAreaAlarm.x1, kAreaAlarm.y1 + 1, kAreaAlarm.x2 - 1, kAreaAlarm.y2 - 1};
      DrawFilledRect(hi, clipArea, kColorPillPressed, 9);
    }
    DrawTextAt(14, 210, clipArea, &jetbrains_mono_bold_20, kColorGreen, Symbols::spa);
    DrawTextAt(40, 213, clipArea, &jetbrains_mono_14, kColorGreen, breatheBuf);
    DrawTextAt(142, 210, clipArea, &jetbrains_mono_bold_20, lastAlarmEnabled ? kColorYellow : kColorDim, Symbols::bell);
    DrawTextAt(166, 213, clipArea, &jetbrains_mono_14, lastAlarmEnabled ? kColorWhite : kColorDim, alarmBuf);
  }

  return LV_DESIGN_RES_OK;
}

void AtAGlance::UpdateAll(bool force) {
  UpdateTopBar(force);
  UpdateWeatherCard(force);
  UpdateStepsCard(force);
  UpdateHeartCard(force);
  UpdateHomeCard(force);
  UpdateBottomPill(force);
}

void AtAGlance::UpdateTopBar(bool force) {
  bool dirty = false;
  const auto nowDt = dateTimeController.CurrentDateTime();
  const uint32_t dateKey = (static_cast<uint32_t>(dateTimeController.Year()) << 9) |
                           (static_cast<uint32_t>(dateTimeController.Month()) << 5) |
                           static_cast<uint32_t>(dateTimeController.Day());
  const bool h12 = (settingsController.GetClockType() == Controllers::Settings::ClockType::H12);
  if (force || dateKey != lastDateKey || h12 != lastTopH12) {
    lastDateKey = dateKey;
    lastTopH12 = h12;
    const time_t ttTime = std::chrono::system_clock::to_time_t(std::chrono::time_point_cast<std::chrono::system_clock::duration>(nowDt));
    tm* tmTime = std::localtime(&ttTime);
    int weekNum = 1;
    if (tmTime != nullptr) {
      if (h12) {
        // %U: Sunday-based week number (00..53)
        weekNum = (tmTime->tm_yday + 7 - tmTime->tm_wday) / 7;
      } else {
        // %V: ISO 8601 week number (01..53)
        auto isLeap = [](int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); };
        const int year = tmTime->tm_year + 1900;
        const int isoWday = (tmTime->tm_wday + 6) % 7;
        int thuYday = tmTime->tm_yday - isoWday + 3;
        const int yearDays = isLeap(year) ? 366 : 365;
        if (thuYday < 0) {
          thuYday += isLeap(year - 1) ? 366 : 365;
        } else if (thuYday >= yearDays) {
          thuYday -= yearDays;
        }
        weekNum = (thuYday / 7) + 1;
      }
    }
    char dow[8];
    char mon[8];
    CopyUpper(dow, sizeof(dow), dateTimeController.DayOfWeekShortToString());
    CopyUpper(mon, sizeof(mon), dateTimeController.MonthShortToString());
    std::snprintf(dateBuf, sizeof(dateBuf), "%s %02d %s W%02d", dow, dateTimeController.Day(), mon, weekNum);
    dirty = true;
  }

  const bool bleConn = bleController.IsConnected();
  if (force || bleConn != lastBleConnected) {
    lastBleConnected = bleConn;
    dirty = true;
  }

  const uint8_t pct = std::min<uint8_t>(100, batteryController.PercentRemaining());
  const bool power = batteryController.IsPowerPresent();
  const bool charging = batteryController.IsCharging();
  if (force || pct != lastBattPct || power != lastPowerPresent || charging != lastIsCharging) {
    lastBattPct = pct;
    lastPowerPresent = power;
    lastIsCharging = charging;

    std::snprintf(battBuf, sizeof(battBuf), "%u%%", static_cast<unsigned>(pct));
    battColor = kColorGreen;
    if (charging || power) {
      battColor = kColorCyan;
    } else if (pct <= 15) {
      battColor = kColorRed;
    } else if (pct <= 35) {
      battColor = kColorAmber;
    }
    battTextColor = (charging || power) ? kColorCyan : (pct <= 15 ? kColorRed : kColorWhite);
    const int16_t rawW = static_cast<int16_t>((static_cast<uint32_t>(pct) * 14U + 50U) / 100U);
    battFillW = (rawW > 0) ? std::clamp<int16_t>(rawW, 1, 14) : 0;
    dirty = true;
  }

  if (dirty && !force && canvasObj != nullptr) {
    lv_obj_invalidate_area(canvasObj, &kAreaTopBar);
  }
}

void AtAGlance::UpdateWeatherCard(bool force) {
  const bool imperial = (settingsController.GetWeatherFormat() == Controllers::Settings::WeatherFormat::Imperial);
  if (weatherService == nullptr) {
    if (force) {
      weatherIconSym = Symbols::cloud;
      weatherIconColor = kColorDim;
      weatherTempColor = kColorMuted;
      std::snprintf(weatherTempBuf, sizeof(weatherTempBuf), "--\xC2\xB0%c", imperial ? 'F' : 'C');
      std::strncpy(weatherRangeBuf, "H:-- L:--", sizeof(weatherRangeBuf) - 1);
      weatherRangeBuf[sizeof(weatherRangeBuf) - 1] = '\0';
      std::strncpy(weatherLocBuf, "No data", sizeof(weatherLocBuf) - 1);
      weatherLocBuf[sizeof(weatherLocBuf) - 1] = '\0';
    }
    return;
  }

  const auto optCur = weatherService->Current();
  const uint32_t hVer = weatherService->GetHourlyVersion();
  const bool hasCur = optCur.has_value();
  const int16_t curX10 = hasCur ? optCur->temperature.PreciseCelsius() : 0x7FFF;
  const auto icon = hasCur ? optCur->iconId : Controllers::SimpleWeatherService::Icons::Unknown;
  const bool night = weatherService->IsNight();

  int16_t minC = 0x7FFF;
  int16_t maxC = -0x7FFF;
  const uint8_t hCount = std::min<uint8_t>(24, weatherService->GetHourlyCount());
  for (uint8_t i = 0; i < hCount; ++i) {
    const auto& e = weatherService->GetHourlyEntry(i);
    if (e.tempC < minC) {
      minC = e.tempC;
    }
    if (e.tempC > maxC) {
      maxC = e.tempC;
    }
  }
  if (hCount == 0 && hasCur) {
    const int16_t cMin = optCur->minTemperature.Celsius();
    const int16_t cMax = optCur->maxTemperature.Celsius();
    if (cMin > -100 && cMax > -100) {
      minC = cMin;
      maxC = cMax;
    }
  }

  char locBuf[16];
  if (hasCur && optCur->location[0] != '\0') {
    std::strncpy(locBuf, optCur->location.data(), sizeof(locBuf) - 1);
    locBuf[sizeof(locBuf) - 1] = '\0';
  } else {
    std::strncpy(locBuf, hasCur ? "Weather" : "No data", sizeof(locBuf) - 1);
    locBuf[sizeof(locBuf) - 1] = '\0';
  }

  const bool changed = force || hVer != lastHourlyVersion || hasCur != lastHasWeather || curX10 != lastWeatherTempX10 ||
                       static_cast<uint8_t>(icon) != lastWeatherIcon || night != lastWeatherNight || imperial != lastImperial ||
                       minC != lastMinC || maxC != lastMaxC || std::strcmp(locBuf, lastLocation) != 0;
  if (!changed) {
    return;
  }

  lastHourlyVersion = hVer;
  lastHasWeather = hasCur;
  lastWeatherTempX10 = curX10;
  lastWeatherIcon = static_cast<uint8_t>(icon);
  lastWeatherNight = night;
  lastImperial = imperial;
  lastMinC = minC;
  lastMaxC = maxC;
  std::strncpy(lastLocation, locBuf, sizeof(lastLocation) - 1);
  lastLocation[sizeof(lastLocation) - 1] = '\0';

  if (hasCur) {
    const int16_t curC = optCur->temperature.Celsius();
    const int16_t dispT = imperial ? optCur->temperature.Fahrenheit() : curC;
    weatherIconSym = Symbols::GetSymbol(icon, night);
    weatherIconColor = WeatherIconColor(icon);
    if (curC > -100) {
      std::snprintf(weatherTempBuf, sizeof(weatherTempBuf), "%d\xC2\xB0%c", static_cast<int>(dispT), imperial ? 'F' : 'C');
      weatherTempColor = WeatherTempColor(curC);
    } else {
      std::snprintf(weatherTempBuf, sizeof(weatherTempBuf), "--\xC2\xB0%c", imperial ? 'F' : 'C');
      weatherTempColor = kColorMuted;
    }
  } else {
    weatherIconSym = Symbols::cloud;
    weatherIconColor = kColorDim;
    std::snprintf(weatherTempBuf, sizeof(weatherTempBuf), "--\xC2\xB0%c", imperial ? 'F' : 'C');
    weatherTempColor = kColorMuted;
  }

  if (minC <= maxC) {
    std::snprintf(weatherRangeBuf,
                  sizeof(weatherRangeBuf),
                  "H:%d\xC2\xB0 L:%d\xC2\xB0",
                  static_cast<int>(ConvertTemp(maxC, imperial)),
                  static_cast<int>(ConvertTemp(minC, imperial)));
  } else {
    std::strncpy(weatherRangeBuf, "H:-- L:--", sizeof(weatherRangeBuf) - 1);
    weatherRangeBuf[sizeof(weatherRangeBuf) - 1] = '\0';
  }

  TruncateWithEllipsis(weatherLocBuf, sizeof(weatherLocBuf), locBuf, &jetbrains_mono_14, 94);
  if (!force) {
    InvalidateRegion(Region::Weather);
  }
}

void AtAGlance::UpdateStepsCard(bool force) {
  const uint32_t steps = motionController.NbSteps();
  const uint32_t goal = std::max<uint32_t>(1U, settingsController.GetStepsGoal());
  if (!force && steps == lastSteps && goal == lastStepsGoal) {
    return;
  }
  lastSteps = steps;
  lastStepsGoal = goal;

  FormatWithCommas(stepsBuf, sizeof(stepsBuf), steps);
  stepsGoalMet = (steps >= goal);
  stepsRatio = static_cast<uint16_t>(std::min<uint32_t>(1000U, stepsGoalMet ? 1000U : ((steps * 1000U) / goal)));
  if (!force) {
    InvalidateRegion(Region::Steps);
  }
}

void AtAGlance::UpdateHeartCard(bool force) {
  const uint8_t hr = heartRateController.HeartRate();
  const uint8_t avg = heartRateController.LastBurstAvg();
  const bool active = (heartRateController.State() == Controllers::HeartRateController::States::Running && hr > 0);
  if (!force && active == lastHrActive && hr == lastHr && avg == lastHrAvg) {
    return;
  }
  lastHrActive = active;
  lastHr = hr;
  lastHrAvg = avg;

  const uint8_t displayHr = active ? hr : avg;
  if (displayHr > 0) {
    std::snprintf(heartBuf, sizeof(heartBuf), "%u", static_cast<unsigned>(displayHr));
  } else {
    std::strncpy(heartBuf, "--", sizeof(heartBuf) - 1);
    heartBuf[sizeof(heartBuf) - 1] = '\0';
  }
  if (!force) {
    InvalidateRegion(Region::Heart);
  }
}

void AtAGlance::UpdateHomeCard(bool force) {
  if (haService == nullptr) {
    if (force) {
      std::strncpy(homeTempBuf, "--.-\xC2\xB0", sizeof(homeTempBuf) - 1);
      homeTempBuf[sizeof(homeTempBuf) - 1] = '\0';
      std::strncpy(homeLightsBuf, "--", sizeof(homeLightsBuf) - 1);
      homeLightsBuf[sizeof(homeLightsBuf) - 1] = '\0';
    }
    return;
  }

  const uint32_t tVer = haService->GetTempsVersion();
  const uint32_t thVer = haService->GetThermostatVersion();
  const uint32_t lVer = haService->GetLightsVersion();
  const bool imperial = (settingsController.GetWeatherFormat() == Controllers::Settings::WeatherFormat::Imperial);

  if (!force && tVer == lastHaTempsVer && thVer == lastHaThermVer && lVer == lastHaLightsVer && imperial == lastHomeImperial) {
    return;
  }
  lastHaTempsVer = tVer;
  lastHaThermVer = thVer;
  lastHaLightsVer = lVer;
  const bool imperialChanged = (imperial != lastHomeImperial);
  lastHomeImperial = imperial;

  bool hasIndoor = false;
  int16_t indoorX10 = 0;
  for (uint8_t i = 0; i < Controllers::HomeAssistantService::NumTemps; ++i) {
    const auto& s = haService->GetTempSensor(i);
    if (s.valid) {
      hasIndoor = true;
      indoorX10 = s.tempX10;
      break;
    }
  }
  if (!hasIndoor && haService->HasThermostatCurrent()) {
    hasIndoor = true;
    indoorX10 = haService->GetThermostatCurrentX10();
  }

  uint8_t lightsOn = 0;
  for (uint8_t i = 0; i < Controllers::HomeAssistantService::NumLights; ++i) {
    const auto& lt = haService->GetLight(i);
    if (lt.brightness > 0 && std::strcmp(lt.name, "All") != 0) {
      ++lightsOn;
    }
  }

  bool dirty = false;
  if (force || imperialChanged || hasIndoor != lastHasIndoor || indoorX10 != lastIndoorX10) {
    lastHasIndoor = hasIndoor;
    lastIndoorX10 = indoorX10;
    if (hasIndoor) {
      int32_t valX10 = indoorX10;
      if (imperial) {
        valX10 = (valX10 * 9 + (valX10 >= 0 ? 2 : -2)) / 5 + 320;
      }
      const int32_t absX10 = std::abs(valX10);
      std::snprintf(homeTempBuf,
                    sizeof(homeTempBuf),
                    "%s%ld.%ld\xC2\xB0",
                    (valX10 < 0) ? "-" : "",
                    static_cast<long>(absX10 / 10),
                    static_cast<long>(absX10 % 10));
    } else {
      std::strncpy(homeTempBuf, "--.-\xC2\xB0", sizeof(homeTempBuf) - 1);
      homeTempBuf[sizeof(homeTempBuf) - 1] = '\0';
    }
    dirty = true;
  }

  if (force || lightsOn != lastLightsOn) {
    lastLightsOn = lightsOn;
    std::snprintf(homeLightsBuf, sizeof(homeLightsBuf), "%u on", static_cast<unsigned>(lightsOn));
    dirty = true;
  }

  if (dirty && !force) {
    InvalidateRegion(Region::Home);
  }
}

void AtAGlance::UpdateBottomPill(bool force) {
  bool dirty = false;
  const auto& stats = breatheController.GetStats();
  const uint16_t streak = breatheController.GetEffectiveStreak();
  const uint32_t totalMin = stats.totalMinutes;
  const uint16_t totalSessions = stats.totalSessions;
  if (force || streak != lastStreak || totalMin != lastMindfulMin || totalSessions != lastSessions) {
    lastStreak = streak;
    lastMindfulMin = totalMin;
    lastSessions = totalSessions;
    if (totalSessions > 0) {
      std::snprintf(breatheBuf, sizeof(breatheBuf), "%ud %lum", static_cast<unsigned>(streak), static_cast<unsigned long>(totalMin));
    } else {
      std::strncpy(breatheBuf, "Breathe", sizeof(breatheBuf) - 1);
      breatheBuf[sizeof(breatheBuf) - 1] = '\0';
    }
    dirty = true;
  }

  const bool alarmOn = alarmController.IsEnabled();
  const uint8_t ah = alarmController.Hours();
  const uint8_t am = alarmController.Minutes();
  const bool h12 = (settingsController.GetClockType() == Controllers::Settings::ClockType::H12);
  if (force || alarmOn != lastAlarmEnabled || ah != lastAlarmH || am != lastAlarmM || h12 != lastH12) {
    lastAlarmEnabled = alarmOn;
    lastAlarmH = ah;
    lastAlarmM = am;
    lastH12 = h12;
    if (alarmOn) {
      if (h12) {
        const uint8_t h12Val = (ah % 12 == 0) ? 12 : (ah % 12);
        std::snprintf(alarmBuf, sizeof(alarmBuf), "%u:%02u%c", static_cast<unsigned>(h12Val), static_cast<unsigned>(am), ah >= 12 ? 'p' : 'a');
      } else {
        std::snprintf(alarmBuf, sizeof(alarmBuf), "%02u:%02u", static_cast<unsigned>(ah), static_cast<unsigned>(am));
      }
    } else {
      std::strncpy(alarmBuf, "Off", sizeof(alarmBuf) - 1);
      alarmBuf[sizeof(alarmBuf) - 1] = '\0';
    }
    dirty = true;
  }

  if (dirty && !force) {
    InvalidateRegion(Region::Breathe);
  }
}
