#include "displayapp/screens/settings/SettingDisplay.h"
#include <array>
#include <cstdio>
#include "displayapp/DisplayApp.h"
#include "displayapp/screens/BentoUi.h"
#include "displayapp/widgets/PageIndicator.h"

using namespace Pinetime::Applications::Screens;

namespace {
  using BriLevel = Pinetime::Controllers::BrightnessController::Levels;
  using WakeMode = Pinetime::Controllers::Settings::WakeUpMode;

  constexpr std::array<BriLevel, 3> kBriLevels {BriLevel::Low, BriLevel::Medium, BriLevel::High};
  constexpr std::array<const char*, 3> kBriNames {"Low", "Med", "High"};
  constexpr std::array<uint16_t, 6> kTimeouts {5000, 7000, 10000, 15000, 20000, 30000};

  class DisplayBrightnessPage : public Screen {
  public:
    DisplayBrightnessPage(Pinetime::Controllers::Settings& settings,
                          Pinetime::Controllers::BrightnessController& brightness,
                          Pinetime::Controllers::MotorController& motor)
      : settings {settings}, brightness {brightness}, motor {motor}, pageIndicator {0, 2} {
      BentoUi::SetScreenBg();
      pageIndicator.Create();
      BentoUi::MakeHeader("Display", BentoUi::kAmber, "1/2");

      lv_obj_t* l1 = BentoUi::MakeLabel(lv_scr_act(), "BRIGHTNESS", BentoUi::kMuted, &jetbrains_mono_14, true);
      lv_obj_set_pos(l1, 12, 34);
      for (size_t i = 0; i < kBriLevels.size(); ++i) {
        const lv_coord_t x = static_cast<lv_coord_t>(10 + i * 74);
        briBtns[i] = BentoUi::MakeButton(lv_scr_act(), x, 52, 68, 38, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, EventCb);
        briLbls[i] = BentoUi::MakeLabel(briBtns[i], kBriNames[i], BentoUi::kMuted, &jetbrains_mono_14, true);
        lv_obj_align(briLbls[i], briBtns[i], LV_ALIGN_CENTER, 0, 0);
      }

      lv_obj_t* l2 = BentoUi::MakeLabel(lv_scr_act(), "SCREEN TIMEOUT", BentoUi::kMuted, &jetbrains_mono_14, true);
      lv_obj_set_pos(l2, 12, 98);
      char buf[6];
      for (size_t i = 0; i < kTimeouts.size(); ++i) {
        const lv_coord_t x = static_cast<lv_coord_t>(10 + (i % 3) * 74);
        const lv_coord_t y = static_cast<lv_coord_t>(116 + (i / 3) * 38);
        std::snprintf(buf, sizeof(buf), "%us", static_cast<unsigned int>(kTimeouts[i] / 1000U));
        toBtns[i] = BentoUi::MakeButton(lv_scr_act(), x, y, 68, 33, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, EventCb);
        toLbls[i] = BentoUi::MakeLabel(toBtns[i], buf, BentoUi::kMuted, &jetbrains_mono_14, false);
        lv_obj_align(toLbls[i], toBtns[i], LV_ALIGN_CENTER, 0, 0);
      }

      aodBtn = BentoUi::MakeButton(lv_scr_act(), 10, 196, 216, 36, 11, BentoUi::kSurface, BentoUi::kBorder, 1, this, EventCb);
      lv_btn_set_layout(aodBtn, LV_LAYOUT_OFF);
      lv_obj_t* aodLbl = BentoUi::MakeLabel(aodBtn, "Always On", LV_COLOR_WHITE, &jetbrains_mono_14, true);
      lv_obj_align(aodLbl, aodBtn, LV_ALIGN_IN_LEFT_MID, 12, 0);
      aodTrack = BentoUi::MakeToggle(aodBtn, 158, 7, 46, 22, &aodKnob);
      lv_obj_set_click(aodTrack, false);
      lv_obj_set_click(aodKnob, false);

      RefreshUI();
    }

    ~DisplayBrightnessPage() override {
      lv_obj_clean(lv_scr_act());
    }

  private:
    static void EventCb(lv_obj_t* obj, lv_event_t event) {
      if (event != LV_EVENT_CLICKED) {
        return;
      }
      auto* self = static_cast<DisplayBrightnessPage*>(lv_obj_get_user_data(obj));
      if (self != nullptr) {
        self->OnClick(obj);
      }
    }

    void OnClick(lv_obj_t* obj) {
      for (size_t i = 0; i < kBriLevels.size(); ++i) {
        if (obj == briBtns[i]) {
          settings.SetBrightness(kBriLevels[i]);
          brightness.Set(kBriLevels[i]);
          motor.RunUiHaptic(12);
          RefreshUI();
          return;
        }
      }
      for (size_t i = 0; i < kTimeouts.size(); ++i) {
        if (obj == toBtns[i]) {
          settings.SetScreenTimeOut(kTimeouts[i]);
          motor.RunUiHaptic(12);
          RefreshUI();
          return;
        }
      }
      if (obj == aodBtn) {
        settings.SetAlwaysOnDisplaySetting(!settings.GetAlwaysOnDisplaySetting());
        motor.RunUiHaptic(14);
        RefreshUI();
      }
    }

    void RefreshUI() {
      const auto curBri = settings.GetBrightness();
      for (size_t i = 0; i < kBriLevels.size(); ++i) {
        BentoUi::SetPillState(briBtns[i], briLbls[i], curBri == kBriLevels[i], BentoUi::kAmber, BentoUi::kAmberBg);
      }
      const uint32_t curTo = settings.GetScreenTimeOut();
      for (size_t i = 0; i < kTimeouts.size(); ++i) {
        BentoUi::SetPillState(toBtns[i], toLbls[i], curTo == kTimeouts[i], BentoUi::kCyan, BentoUi::kCyanBg);
      }
      BentoUi::SetToggleState(aodTrack, aodKnob, settings.GetAlwaysOnDisplaySetting(), BentoUi::kGreen);
    }

    Pinetime::Controllers::Settings& settings;
    Pinetime::Controllers::BrightnessController& brightness;
    Pinetime::Controllers::MotorController& motor;
    Pinetime::Applications::Widgets::PageIndicator pageIndicator;

    std::array<lv_obj_t*, 3> briBtns {};
    std::array<lv_obj_t*, 3> briLbls {};
    std::array<lv_obj_t*, 6> toBtns {};
    std::array<lv_obj_t*, 6> toLbls {};
    lv_obj_t* aodBtn = nullptr;
    lv_obj_t* aodTrack = nullptr;
    lv_obj_t* aodKnob = nullptr;
  };

  class DisplayWakeUpPage : public Screen {
  public:
    DisplayWakeUpPage(Pinetime::Applications::DisplayApp* app,
                      Pinetime::Controllers::Settings& settings,
                      Pinetime::Controllers::MotorController& motor)
      : app {app}, settings {settings}, motor {motor}, pageIndicator {1, 2} {
      BentoUi::SetScreenBg();
      pageIndicator.Create();
      BentoUi::MakeHeader("Display", BentoUi::kAmber, "2/2");

      lv_obj_t* l1 = BentoUi::MakeLabel(lv_scr_act(), "WAKE UP GESTURES", BentoUi::kMuted, &jetbrains_mono_14, true);
      lv_obj_set_pos(l1, 12, 34);

      struct WakeSpec {
        WakeMode mode;
        const char* label;
        lv_coord_t x;
        lv_coord_t y;
        lv_coord_t w;
        lv_color_t accent;
        lv_color_t bg;
      };
      constexpr std::array<WakeSpec, 5> kSpecs {{
        {WakeMode::SingleTap, "Single Tap", 10, 53, 104, BentoUi::kCyan, BentoUi::kCyanBg},
        {WakeMode::DoubleTap, "Double Tap", 122, 53, 104, BentoUi::kCyan, BentoUi::kCyanBg},
        {WakeMode::RaiseWrist, "Raise Wrist", 10, 108, 104, BentoUi::kGreen, BentoUi::kGreenBg},
        {WakeMode::LowerWrist, "Lower Wrist", 122, 108, 104, BentoUi::kGreen, BentoUi::kGreenBg},
        {WakeMode::Shake, "Shake Wake", 10, 163, 138, BentoUi::kAmber, BentoUi::kAmberBg},
      }};

      for (size_t i = 0; i < kSpecs.size(); ++i) {
        wakeBtns[i] = BentoUi::MakeButton(lv_scr_act(), kSpecs[i].x, kSpecs[i].y, kSpecs[i].w, 47, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, EventCb);
        wakeLbls[i] = BentoUi::MakeLabel(wakeBtns[i], kSpecs[i].label, BentoUi::kMuted, &jetbrains_mono_14, true);
        lv_obj_align(wakeLbls[i], wakeBtns[i], LV_ALIGN_CENTER, 0, 0);
      }

      calibBtn = BentoUi::MakeButton(lv_scr_act(), 156, 163, 70, 47, 10, BentoUi::kIndigoBg, BentoUi::kIndigo, 1, this, EventCb);
      lv_obj_t* calibLbl = BentoUi::MakeLabel(calibBtn, "Calib>", BentoUi::kIndigo, &jetbrains_mono_14, true);
      lv_obj_align(calibLbl, calibBtn, LV_ALIGN_CENTER, 0, 0);

      lv_obj_t* hint = BentoUi::MakeLabel(lv_scr_act(), "Single or Double only", BentoUi::kMuted, &jetbrains_mono_14, true);
      lv_obj_align(hint, lv_scr_act(), LV_ALIGN_IN_BOTTOM_MID, -2, -8);

      RefreshUI();
    }

    ~DisplayWakeUpPage() override {
      lv_obj_clean(lv_scr_act());
    }

  private:
    static constexpr std::array<WakeMode, 5> kModes {
      WakeMode::SingleTap,
      WakeMode::DoubleTap,
      WakeMode::RaiseWrist,
      WakeMode::LowerWrist,
      WakeMode::Shake,
    };

    static void EventCb(lv_obj_t* obj, lv_event_t event) {
      if (event != LV_EVENT_CLICKED) {
        return;
      }
      auto* self = static_cast<DisplayWakeUpPage*>(lv_obj_get_user_data(obj));
      if (self != nullptr) {
        self->OnClick(obj);
      }
    }

    void OnClick(lv_obj_t* obj) {
      for (size_t i = 0; i < kModes.size(); ++i) {
        if (obj == wakeBtns[i]) {
          settings.setWakeUpMode(kModes[i], !settings.isWakeUpModeOn(kModes[i]));
          motor.RunUiHaptic(12);
          RefreshUI();
          return;
        }
      }
      if (obj == calibBtn) {
        motor.RunUiHaptic(12);
        app->StartApp(Pinetime::Applications::Apps::SettingShakeThreshold, Pinetime::Applications::DisplayApp::FullRefreshDirections::Up);
      }
    }

    void RefreshUI() {
      const std::array<lv_color_t, 5> accents {BentoUi::kCyan, BentoUi::kCyan, BentoUi::kGreen, BentoUi::kGreen, BentoUi::kAmber};
      const std::array<lv_color_t, 5> bgs {BentoUi::kCyanBg, BentoUi::kCyanBg, BentoUi::kGreenBg, BentoUi::kGreenBg, BentoUi::kAmberBg};
      for (size_t i = 0; i < kModes.size(); ++i) {
        BentoUi::SetPillState(wakeBtns[i], wakeLbls[i], settings.isWakeUpModeOn(kModes[i]), accents[i], bgs[i]);
      }
    }

    Pinetime::Applications::DisplayApp* app;
    Pinetime::Controllers::Settings& settings;
    Pinetime::Controllers::MotorController& motor;
    Pinetime::Applications::Widgets::PageIndicator pageIndicator;

    std::array<lv_obj_t*, 5> wakeBtns {};
    std::array<lv_obj_t*, 5> wakeLbls {};
    lv_obj_t* calibBtn = nullptr;
  };
}

SettingDisplay::SettingDisplay(DisplayApp* app,
                               Controllers::Settings& settingsController,
                               Controllers::BrightnessController& brightnessController,
                               Controllers::MotorController& motorController)
  : app {app},
    settingsController {settingsController},
    brightnessController {brightnessController},
    motorController {motorController},
    screens {app,
             0,
             {[this]() -> std::unique_ptr<Screen> {
                return CreateScreen(0);
              },
              [this]() -> std::unique_ptr<Screen> {
                return CreateScreen(1);
              }},
             ScreenListModes::UpDown} {
}

SettingDisplay::~SettingDisplay() {
  lv_obj_clean(lv_scr_act());
  settingsController.SaveSettings();
}

bool SettingDisplay::OnTouchEvent(TouchEvents event) {
  return screens.OnTouchEvent(event);
}

std::unique_ptr<Screen> SettingDisplay::CreateScreen(unsigned int screenNum) {
  if (screenNum == 0) {
    return std::make_unique<DisplayBrightnessPage>(settingsController, brightnessController, motorController);
  }
  return std::make_unique<DisplayWakeUpPage>(app, settingsController, motorController);
}
