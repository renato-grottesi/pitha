#include "displayapp/screens/settings/SettingUnitsTime.h"
#include "displayapp/DisplayApp.h"
#include "displayapp/screens/BentoUi.h"
#include "displayapp/screens/Symbols.h"

using namespace Pinetime::Applications::Screens;

namespace {
  void UnitsEventCb(lv_obj_t* obj, lv_event_t event) {
    if (event != LV_EVENT_CLICKED) {
      return;
    }
    auto* screen = static_cast<SettingUnitsTime*>(lv_obj_get_user_data(obj));
    if (screen != nullptr) {
      screen->OnButtonEvent(obj);
    }
  }
}

SettingUnitsTime::SettingUnitsTime(DisplayApp* app, Controllers::Settings& settingsController, Controllers::MotorController& motorController)
  : app {app}, settingsController {settingsController}, motorController {motorController} {
  BentoUi::SetScreenBg();
  BentoUi::MakeHeader("Units & Time", BentoUi::kCyan);

  lv_obj_t* l1 = BentoUi::MakeLabel(lv_scr_act(), "TIME FORMAT", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_set_pos(l1, 12, 38);

  btn12h = BentoUi::MakeButton(lv_scr_act(), 10, 56, 106, 44, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, UnitsEventCb);
  lbl12h = BentoUi::MakeLabel(btn12h, "12-hour", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_align(lbl12h, btn12h, LV_ALIGN_CENTER, 0, 0);

  btn24h = BentoUi::MakeButton(lv_scr_act(), 124, 56, 106, 44, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, UnitsEventCb);
  lbl24h = BentoUi::MakeLabel(btn24h, "24-hour", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_align(lbl24h, btn24h, LV_ALIGN_CENTER, 0, 0);

  lv_obj_t* l2 = BentoUi::MakeLabel(lv_scr_act(), "WEATHER UNITS", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_set_pos(l2, 12, 110);

  btnMetric = BentoUi::MakeButton(lv_scr_act(), 10, 128, 106, 44, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, UnitsEventCb);
  lblMetric = BentoUi::MakeLabel(btnMetric, "Metric (C)", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_align(lblMetric, btnMetric, LV_ALIGN_CENTER, 0, 0);

  btnImperial = BentoUi::MakeButton(lv_scr_act(), 124, 128, 106, 44, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, UnitsEventCb);
  lblImperial = BentoUi::MakeLabel(btnImperial, "Imp. (F)", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_align(lblImperial, btnImperial, LV_ALIGN_CENTER, 0, 0);

  btnDateTime = BentoUi::MakeButton(lv_scr_act(), 10, 186, 220, 44, 12, BentoUi::kSurface, BentoUi::kBorder, 1, this, UnitsEventCb);
  lv_btn_set_layout(btnDateTime, LV_LAYOUT_OFF);
  lv_obj_t* ico = BentoUi::MakeLabel(btnDateTime, Symbols::clock, BentoUi::kAmber, &jetbrains_mono_bold_20, true);
  lv_obj_align(ico, btnDateTime, LV_ALIGN_IN_LEFT_MID, 14, 0);
  lv_obj_t* dtLbl = BentoUi::MakeLabel(btnDateTime, "Set Date & Time", LV_COLOR_WHITE, &jetbrains_mono_14, true);
  lv_obj_align(dtLbl, ico, LV_ALIGN_OUT_RIGHT_MID, 10, 0);
  lv_obj_t* chev = BentoUi::MakeLabel(btnDateTime, ">", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_align(chev, btnDateTime, LV_ALIGN_IN_RIGHT_MID, -12, 0);

  RefreshPills();
}

SettingUnitsTime::~SettingUnitsTime() {
  lv_obj_clean(lv_scr_act());
  settingsController.SaveSettings();
}

void SettingUnitsTime::RefreshPills() {
  const bool is12h = (settingsController.GetClockType() == Controllers::Settings::ClockType::H12);
  BentoUi::SetPillState(btn12h, lbl12h, is12h, BentoUi::kCyan, BentoUi::kCyanBg);
  BentoUi::SetPillState(btn24h, lbl24h, !is12h, BentoUi::kCyan, BentoUi::kCyanBg);

  const bool isMetric = (settingsController.GetWeatherFormat() == Controllers::Settings::WeatherFormat::Metric);
  BentoUi::SetPillState(btnMetric, lblMetric, isMetric, BentoUi::kGreen, BentoUi::kGreenBg);
  BentoUi::SetPillState(btnImperial, lblImperial, !isMetric, BentoUi::kGreen, BentoUi::kGreenBg);
}

void SettingUnitsTime::OnButtonEvent(lv_obj_t* obj) {
  if (obj == btn12h) {
    settingsController.SetClockType(Controllers::Settings::ClockType::H12);
    motorController.RunUiHaptic(12);
    RefreshPills();
  } else if (obj == btn24h) {
    settingsController.SetClockType(Controllers::Settings::ClockType::H24);
    motorController.RunUiHaptic(12);
    RefreshPills();
  } else if (obj == btnMetric) {
    settingsController.SetWeatherFormat(Controllers::Settings::WeatherFormat::Metric);
    motorController.RunUiHaptic(12);
    RefreshPills();
  } else if (obj == btnImperial) {
    settingsController.SetWeatherFormat(Controllers::Settings::WeatherFormat::Imperial);
    motorController.RunUiHaptic(12);
    RefreshPills();
  } else if (obj == btnDateTime) {
    motorController.RunUiHaptic(12);
    app->StartApp(Apps::SettingSetDateTime, DisplayApp::FullRefreshDirections::Up);
    running = false;
  }
}
