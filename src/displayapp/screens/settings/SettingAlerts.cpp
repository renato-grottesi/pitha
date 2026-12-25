#include "displayapp/screens/settings/SettingAlerts.h"
#include "displayapp/screens/BentoUi.h"

using namespace Pinetime::Applications::Screens;

namespace {
  constexpr std::array<Pinetime::Controllers::Settings::ChimesOption, 3> kChimeModes {
    Pinetime::Controllers::Settings::ChimesOption::None,
    Pinetime::Controllers::Settings::ChimesOption::Hours,
    Pinetime::Controllers::Settings::ChimesOption::HalfHours,
  };
  constexpr std::array<const char*, 3> kChimeNames {"Off", "1h", "30m"};

  void AlertsEventCb(lv_obj_t* obj, lv_event_t event) {
    if (event != LV_EVENT_CLICKED) {
      return;
    }
    auto* screen = static_cast<SettingAlerts*>(lv_obj_get_user_data(obj));
    if (screen != nullptr) {
      screen->OnButtonEvent(obj);
    }
  }
}

SettingAlerts::SettingAlerts(Controllers::Settings& settingsController, Controllers::MotorController& motorController)
  : settingsController {settingsController}, motorController {motorController} {
  BentoUi::SetScreenBg();
  BentoUi::MakeHeader("Alerts", BentoUi::kAmber);

  lv_obj_t* l1 = BentoUi::MakeLabel(lv_scr_act(), "HOURLY CHIMES", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_set_pos(l1, 12, 40);

  for (size_t i = 0; i < kChimeModes.size(); ++i) {
    const lv_coord_t x = static_cast<lv_coord_t>(10 + i * 75);
    chimeBtns[i] = BentoUi::MakeButton(lv_scr_act(), x, 60, 70, 46, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, AlertsEventCb);
    chimeLbls[i] = BentoUi::MakeLabel(chimeBtns[i], kChimeNames[i], BentoUi::kMuted, &jetbrains_mono_14, true);
    lv_obj_align(chimeLbls[i], chimeBtns[i], LV_ALIGN_CENTER, 0, 0);
  }

  lv_obj_t* l2 = BentoUi::MakeLabel(lv_scr_act(), "UI HAPTICS", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_set_pos(l2, 12, 120);

  hapticBtn = BentoUi::MakeButton(lv_scr_act(), 10, 140, 220, 52, 12, BentoUi::kSurface, BentoUi::kBorder, 1, this, AlertsEventCb);
  lv_btn_set_layout(hapticBtn, LV_LAYOUT_OFF);

  lv_obj_t* hTitle = BentoUi::MakeLabel(hapticBtn, "Button Vibration", LV_COLOR_WHITE, &jetbrains_mono_14, true);
  lv_obj_set_pos(hTitle, 12, 9);
  lv_obj_t* hSub = BentoUi::MakeLabel(hapticBtn, "Tap feedback", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_set_pos(hSub, 12, 28);

  toggleTrack = BentoUi::MakeToggle(hapticBtn, 160, 14, 48, 24, &toggleKnob);
  lv_obj_set_click(toggleTrack, false);
  lv_obj_set_click(toggleKnob, false);

  lv_obj_t* hint = BentoUi::MakeLabel(lv_scr_act(), "DND/Sleep: swipe down", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_align(hint, lv_scr_act(), LV_ALIGN_IN_BOTTOM_MID, 0, -10);

  RefreshUI();
}

SettingAlerts::~SettingAlerts() {
  lv_obj_clean(lv_scr_act());
  settingsController.SaveSettings();
}

void SettingAlerts::RefreshUI() {
  const auto curChime = settingsController.GetChimeOption();
  for (size_t i = 0; i < kChimeModes.size(); ++i) {
    BentoUi::SetPillState(chimeBtns[i], chimeLbls[i], curChime == kChimeModes[i], BentoUi::kAmber, BentoUi::kAmberBg);
  }
  BentoUi::SetToggleState(toggleTrack, toggleKnob, settingsController.GetUiHapticsEnabled(), BentoUi::kGreen);
}

void SettingAlerts::OnButtonEvent(lv_obj_t* obj) {
  for (size_t i = 0; i < kChimeModes.size(); ++i) {
    if (obj == chimeBtns[i]) {
      settingsController.SetChimeOption(kChimeModes[i]);
      motorController.RunUiHaptic(12);
      RefreshUI();
      return;
    }
  }
  if (obj == hapticBtn) {
    const bool next = !settingsController.GetUiHapticsEnabled();
    settingsController.SetUiHapticsEnabled(next);
    motorController.SetUiHapticsEnabled(next);
    if (next) {
      motorController.RunUiHaptic(22);
    }
    RefreshUI();
  }
}
