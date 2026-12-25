#include "displayapp/screens/settings/SettingSystem.h"
#include <cstdio>
#include "Version.h"
#include "displayapp/DisplayApp.h"
#include "displayapp/screens/BentoUi.h"

using namespace Pinetime::Applications::Screens;

namespace {
  constexpr std::array<Pinetime::Applications::Apps, 4> kTargets {
    Pinetime::Applications::Apps::BatteryInfo,
    Pinetime::Applications::Apps::FirmwareValidation,
    Pinetime::Applications::Apps::SettingOTA,
    Pinetime::Applications::Apps::SysInfo,
  };

  void SystemEventCb(lv_obj_t* obj, lv_event_t event) {
    if (event != LV_EVENT_CLICKED) {
      return;
    }
    auto* screen = static_cast<SettingSystem*>(lv_obj_get_user_data(obj));
    if (screen != nullptr) {
      screen->OnButtonEvent(obj);
    }
  }
}

SettingSystem::SettingSystem(DisplayApp* app,
                             Controllers::Settings& settingsController,
                             const Controllers::Battery& batteryController,
                             Controllers::FirmwareValidator& validator,
                             Controllers::MotorController& motorController)
  : app {app}, motorController {motorController} {
  BentoUi::SetScreenBg();
  BentoUi::MakeHeader("System", BentoUi::kIndigo);

  char batVal[10];
  char batSub[12];
  std::snprintf(batVal, sizeof(batVal), "%u%%", static_cast<unsigned int>(batteryController.PercentRemaining()));
  const uint16_t mv = batteryController.Voltage();
  std::snprintf(batSub, sizeof(batSub), "%u.%02uV", static_cast<unsigned int>(mv / 1000U), static_cast<unsigned int>((mv % 1000U) / 10U));

  const bool fwOk = validator.IsValidated();
  const auto ota = settingsController.GetDfuAndFsMode();
  const char* otaVal = (ota == Controllers::Settings::DfuAndFsMode::Enabled)             ? "On"
                       : (ota == Controllers::Settings::DfuAndFsMode::EnabledTillReboot) ? "Tmp"
                                                                                         : "Off";
  const char* otaSub = (ota == Controllers::Settings::DfuAndFsMode::Disabled) ? "DFU locked" : "DFU open";

  char verVal[12];
  std::snprintf(verVal, sizeof(verVal), "v%lu.%lu", Version::Major(), Version::Minor());

  struct TileSpec {
    lv_coord_t x;
    lv_coord_t y;
    const char* title;
    const char* val;
    const char* sub;
    lv_color_t col;
    lv_color_t bg;
    lv_color_t border;
  };
  const std::array<TileSpec, 4> specs {{
    {10, 40, "Battery", batVal, batSub, BentoUi::kGreen, BentoUi::kGreenBg, BentoUi::kGreen},
    {124, 40, "Firmware", fwOk ? "OK" : "Val!", fwOk ? "Validated" : "Tap now", BentoUi::kAmber, fwOk ? BentoUi::kSurface : BentoUi::kAmberBg, fwOk ? BentoUi::kBorder : BentoUi::kAmber},
    {10, 136, "OTA & FS", otaVal, otaSub, BentoUi::kCyan, ota == Controllers::Settings::DfuAndFsMode::Disabled ? BentoUi::kSurface : BentoUi::kCyanBg, ota == Controllers::Settings::DfuAndFsMode::Disabled ? BentoUi::kBorder : BentoUi::kCyan},
    {124, 136, "About", verVal, "SysInfo", BentoUi::kMuted, BentoUi::kSurface, BentoUi::kBorder},
  }};

  for (size_t i = 0; i < specs.size(); ++i) {
    tileBtns[i] = BentoUi::MakeButton(lv_scr_act(), specs[i].x, specs[i].y, 106, 88, 14, specs[i].bg, specs[i].border, 1, this, SystemEventCb);
    lv_btn_set_layout(tileBtns[i], LV_LAYOUT_OFF);

    lv_obj_t* t = BentoUi::MakeLabel(tileBtns[i], specs[i].title, BentoUi::kMuted, &jetbrains_mono_14, true);
    lv_obj_set_pos(t, 10, 9);

    lv_obj_t* v = BentoUi::MakeLabel(tileBtns[i], specs[i].val, specs[i].col, &jetbrains_mono_bold_20, false);
    lv_obj_align(v, tileBtns[i], LV_ALIGN_CENTER, 0, 2);

    lv_obj_t* s = BentoUi::MakeLabel(tileBtns[i], specs[i].sub, BentoUi::kMuted, &jetbrains_mono_14, false);
    lv_obj_align(s, tileBtns[i], LV_ALIGN_IN_BOTTOM_MID, 0, -9);
  }
}

SettingSystem::~SettingSystem() {
  lv_obj_clean(lv_scr_act());
}

void SettingSystem::OnButtonEvent(lv_obj_t* obj) {
  for (size_t i = 0; i < tileBtns.size(); ++i) {
    if (obj == tileBtns[i]) {
      motorController.RunUiHaptic(12);
      app->StartApp(kTargets[i], DisplayApp::FullRefreshDirections::Up);
      running = false;
      return;
    }
  }
}
