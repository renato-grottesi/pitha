#include "displayapp/screens/settings/SettingHealth.h"
#include <optional>
#include "displayapp/screens/BentoUi.h"

using namespace Pinetime::Applications::Screens;

namespace {
  struct HrOpt {
    std::optional<uint16_t> intervalS;
    const char* name;
  };

  constexpr std::array<HrOpt, 7> kHrOptions {{
    {std::nullopt, "Off"},
    {0, "Cont"},
    {30, "30s"},
    {60, "1m"},
    {5 * 60, "5m"},
    {10 * 60, "10m"},
    {30 * 60, "30m"},
  }};

  void HealthEventCb(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<SettingHealth*>(lv_obj_get_user_data(obj));
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }
}

SettingHealth::SettingHealth(Controllers::Settings& settingsController,
                             Controllers::HeartRateController& heartRateController,
                             Controllers::MotorController& motorController)
  : settingsController {settingsController}, heartRateController {heartRateController}, motorController {motorController} {
  BentoUi::SetScreenBg();
  BentoUi::MakeHeader("Health", BentoUi::kCoral);

  lv_obj_t* stepCard = BentoUi::MakeCard(lv_scr_act(), 10, 36, 220, 70, 12, BentoUi::kBarBg, BentoUi::kBorder, 1);
  lv_obj_t* sCap = BentoUi::MakeLabel(stepCard, "DAILY STEPS GOAL", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_set_pos(sCap, 10, 6);

  btnMinus = BentoUi::MakeLabeledButton(stepCard, 8, 25, 44, 38, 10, BentoUi::kSurface2, BentoUi::kBorder, 1, "-", LV_COLOR_WHITE, &jetbrains_mono_bold_20, this, HealthEventCb);
  btnPlus = BentoUi::MakeLabeledButton(stepCard, 168, 25, 44, 38, 10, BentoUi::kSurface2, BentoUi::kBorder, 1, "+", LV_COLOR_WHITE, &jetbrains_mono_bold_20, this, HealthEventCb);

  stepValLbl = BentoUi::MakeLabel(stepCard, "", BentoUi::kGreen, &jetbrains_mono_bold_20, false);
  lv_obj_set_auto_realign(stepValLbl, true);
  lv_obj_align(stepValLbl, stepCard, LV_ALIGN_CENTER, 0, 11);

  lv_obj_t* hCap = BentoUi::MakeLabel(lv_scr_act(), "BG HEARTRATE INTERVAL", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_set_pos(hCap, 12, 116);

  for (size_t i = 0; i < 4; ++i) {
    const lv_coord_t x = static_cast<lv_coord_t>(10 + i * 56);
    hrBtns[i] = BentoUi::MakeButton(lv_scr_act(), x, 135, 52, 38, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, HealthEventCb);
    hrLbls[i] = BentoUi::MakeLabel(hrBtns[i], kHrOptions[i].name, BentoUi::kMuted, &jetbrains_mono_14, true);
    lv_obj_align(hrLbls[i], hrBtns[i], LV_ALIGN_CENTER, 0, 0);
  }
  for (size_t i = 4; i < 7; ++i) {
    const lv_coord_t x = static_cast<lv_coord_t>(10 + (i - 4) * 75);
    hrBtns[i] = BentoUi::MakeButton(lv_scr_act(), x, 180, 70, 38, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, HealthEventCb);
    hrLbls[i] = BentoUi::MakeLabel(hrBtns[i], kHrOptions[i].name, BentoUi::kMuted, &jetbrains_mono_14, true);
    lv_obj_align(hrLbls[i], hrBtns[i], LV_ALIGN_CENTER, 0, 0);
  }

  lv_obj_t* hint = BentoUi::MakeLabel(lv_scr_act(), "Hold +/- for 1000", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_align(hint, lv_scr_act(), LV_ALIGN_IN_BOTTOM_MID, 0, -4);

  RefreshUI();
}

SettingHealth::~SettingHealth() {
  lv_obj_clean(lv_scr_act());
  settingsController.SaveSettings();
}

void SettingHealth::RefreshUI() {
  lv_label_set_text_fmt(stepValLbl, "%lu", static_cast<unsigned long>(settingsController.GetStepsGoal()));
  const auto cur = settingsController.GetHeartRateBackgroundMeasurementInterval();
  for (size_t i = 0; i < kHrOptions.size(); ++i) {
    BentoUi::SetPillState(hrBtns[i], hrLbls[i], cur == kHrOptions[i].intervalS, BentoUi::kCoral, BentoUi::kCoralBg);
  }
}

void SettingHealth::OnEvent(lv_obj_t* obj, lv_event_t event) {
  if (obj == btnMinus || obj == btnPlus) {
    int32_t delta = 0;
    if (event == LV_EVENT_SHORT_CLICKED) {
      delta = 500;
    } else if (event == LV_EVENT_LONG_PRESSED || event == LV_EVENT_LONG_PRESSED_REPEAT) {
      delta = 1000;
    } else {
      return;
    }
    int32_t value = static_cast<int32_t>(settingsController.GetStepsGoal()) + ((obj == btnPlus) ? delta : -delta);
    if (value >= 1000 && value <= 500000) {
      settingsController.SetStepsGoal(static_cast<uint32_t>(value));
      motorController.RunUiHaptic(10);
      RefreshUI();
    }
    return;
  }

  if (event == LV_EVENT_CLICKED) {
    for (size_t i = 0; i < kHrOptions.size(); ++i) {
      if (obj == hrBtns[i]) {
        settingsController.SetHeartRateBackgroundMeasurementInterval(kHrOptions[i].intervalS);
        heartRateController.RefreshInterval();
        motorController.RunUiHaptic(12);
        RefreshUI();
        return;
      }
    }
  }
}
