#include "displayapp/screens/settings/Settings.h"
#include <algorithm>
#include <cstdio>
#include <functional>
#include <lvgl/lvgl.h>
#include "displayapp/DisplayApp.h"
#include "displayapp/apps/Apps.h"

using namespace Pinetime::Applications::Screens;

constexpr std::array<List::Applications, Settings::entries.size()> Settings::entries;

auto Settings::CreateScreenList() const {
  std::array<std::function<std::unique_ptr<Screen>()>, nScreens> screenFactories;
  for (size_t i = 0; i < screenFactories.size(); i++) {
    screenFactories[i] = [this, i]() -> std::unique_ptr<Screen> {
      return CreateScreen(i);
    };
  }
  return screenFactories;
}

Settings::Settings(Pinetime::Applications::DisplayApp* app,
                   Pinetime::Controllers::Settings& settingsController,
                   Pinetime::Controllers::HomeAssistantService& haService,
                   Pinetime::Controllers::BrightnessController& brightnessController,
                   const Pinetime::Controllers::Battery& batteryController,
                   Pinetime::Controllers::FirmwareValidator& validator)
  : app {app},
    settingsController {settingsController},
    haService {haService},
    brightnessController {brightnessController},
    batteryController {batteryController},
    validator {validator},
    screens {app,
             std::min<uint8_t>(settingsController.GetSettingsMenu(), static_cast<uint8_t>(nScreens - 1)),
             CreateScreenList(),
             Screens::ScreenListModes::UpDown} {
}

Settings::~Settings() {
  lv_obj_clean(lv_scr_act());
}

bool Settings::OnTouchEvent(Pinetime::Applications::TouchEvents event) {
  return screens.OnTouchEvent(event);
}

std::unique_ptr<Screen> Settings::CreateScreen(unsigned int screenNum) const {
  std::array<List::Applications, entriesPerScreen> pageEntries;
  for (int i = 0; i < entriesPerScreen; i++) {
    pageEntries[i] = entries[screenNum * entriesPerScreen + i];
  }

  char bufs[entriesPerScreen][24] {};
  std::array<const char*, entriesPerScreen> subs {bufs[0], bufs[1], bufs[2], bufs[3]};

  if (screenNum == 0) {
    // 0: Auto Away
    if (haService.IsAutoAwayPendingSync()) {
      std::snprintf(bufs[0], sizeof(bufs[0]), "%s", haService.GetAutoAwayEnabled() ? "ON - Sync pending" : "OFF - Sync pending");
    } else if (!haService.GetAutoAwayEnabled()) {
      std::snprintf(bufs[0], sizeof(bufs[0]), "OFF - Paused");
    } else if (haService.GetAutoAwayStatus() == Controllers::HomeAssistantService::AutoAwayStatus::AwayActive) {
      std::snprintf(bufs[0], sizeof(bufs[0]), "ON - Away active");
    } else {
      std::snprintf(bufs[0], sizeof(bufs[0]), "ON - Home armed");
    }

    // 1: Bluetooth
    if (!settingsController.GetBleRadioEnabled()) {
      std::snprintf(bufs[1], sizeof(bufs[1]), "Disabled");
    } else if (haService.IsBleConnected()) {
      std::snprintf(bufs[1], sizeof(bufs[1]), "Connected");
    } else {
      std::snprintf(bufs[1], sizeof(bufs[1]), "Fast Adv");
    }

    // 2: Display
    const auto bri = settingsController.GetBrightness();
    const char* briName = (bri == Controllers::BrightnessController::Levels::Low)      ? "Low"
                          : (bri == Controllers::BrightnessController::Levels::Medium) ? "Med"
                                                                                       : "High";
    std::snprintf(bufs[2],
                  sizeof(bufs[2]),
                  "%s | %lus | Wake",
                  briName,
                  static_cast<unsigned long>(settingsController.GetScreenTimeOut() / 1000U));

    // 3: Alerts
    const auto ch = settingsController.GetChimeOption();
    const char* chName = (ch == Controllers::Settings::ChimesOption::Hours)       ? "1h"
                         : (ch == Controllers::Settings::ChimesOption::HalfHours) ? "30m"
                                                                                  : "Off";
    std::snprintf(bufs[3], sizeof(bufs[3]), "%s | Hap %s", chName, settingsController.GetUiHapticsEnabled() ? "ON" : "OFF");
  } else {
    // 0: Watch face
    std::snprintf(bufs[0], sizeof(bufs[0]), "Change style");

    // 1: Units & Time
    const char* clk = (settingsController.GetClockType() == Controllers::Settings::ClockType::H12) ? "12h" : "24h";
    const char* wx = (settingsController.GetWeatherFormat() == Controllers::Settings::WeatherFormat::Metric) ? "Metric" : "Imp.";
    std::snprintf(bufs[1], sizeof(bufs[1]), "%s | %s", clk, wx);

    // 2: Health
    const unsigned long stepK = static_cast<unsigned long>(settingsController.GetStepsGoal() / 1000U);
    const auto hr = settingsController.GetHeartRateBackgroundMeasurementInterval();
    const char* hrName = "Off";
    if (hr.has_value()) {
      switch (*hr) {
        case 0:
          hrName = "Cont";
          break;
        case 30:
          hrName = "30s";
          break;
        case 60:
          hrName = "1m";
          break;
        case 300:
          hrName = "5m";
          break;
        case 600:
          hrName = "10m";
          break;
        default:
          hrName = "30m";
          break;
      }
    }
    std::snprintf(bufs[2], sizeof(bufs[2]), "%luk | HR %s", stepK, hrName);

    // 3: System
    if (!validator.IsValidated()) {
      std::snprintf(bufs[3], sizeof(bufs[3]), "FW Validate!");
    } else {
      const auto ota = settingsController.GetDfuAndFsMode();
      const char* otaName = (ota == Controllers::Settings::DfuAndFsMode::Enabled)             ? "On"
                            : (ota == Controllers::Settings::DfuAndFsMode::EnabledTillReboot) ? "Tmp"
                                                                                              : "Off";
      std::snprintf(bufs[3],
                    sizeof(bufs[3]),
                    "%u%% | OTA %s",
                    static_cast<unsigned int>(batteryController.PercentRemaining()),
                    otaName);
    }
  }

  return std::make_unique<Screens::List>(screenNum, nScreens, app, settingsController, pageEntries, subs);
}
