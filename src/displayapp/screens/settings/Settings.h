#pragma once

#include <array>
#include <memory>
#include "components/battery/BatteryController.h"
#include "components/ble/HomeAssistantService.h"
#include "components/brightness/BrightnessController.h"
#include "components/firmwarevalidator/FirmwareValidator.h"
#include "displayapp/screens/List.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/ScreenList.h"
#include "displayapp/screens/Symbols.h"

namespace Pinetime {

  namespace Applications {
    namespace Screens {

      class Settings : public Screen {
      public:
        Settings(DisplayApp* app,
                 Pinetime::Controllers::Settings& settingsController,
                 Pinetime::Controllers::HomeAssistantService& haService,
                 Pinetime::Controllers::BrightnessController& brightnessController,
                 const Pinetime::Controllers::Battery& batteryController,
                 Pinetime::Controllers::FirmwareValidator& validator);
        ~Settings() override;

        bool OnTouchEvent(Pinetime::Applications::TouchEvents event) override;

      private:
        DisplayApp* app;
        auto CreateScreenList() const;
        std::unique_ptr<Screen> CreateScreen(unsigned int screenNum) const;

        Controllers::Settings& settingsController;
        Controllers::HomeAssistantService& haService;
        Controllers::BrightnessController& brightnessController;
        const Controllers::Battery& batteryController;
        Controllers::FirmwareValidator& validator;

        static constexpr int entriesPerScreen = 4;
        static constexpr int nScreens = 2;

        static constexpr std::array<List::Applications, entriesPerScreen * nScreens> entries {{
          {Symbols::shieldAlt, "Auto Away", Apps::SettingAutoAway},
          {Symbols::sun, "Display", Apps::SettingDisplay},
          {Symbols::home, "Watch face", Apps::SettingWatchFace},
          {Symbols::clock, "Units & Time", Apps::SettingUnitsTime},

          {Symbols::bluetooth, "Bluetooth", Apps::SettingBluetooth},
          {Symbols::bell, "Alerts", Apps::SettingAlerts},
          {Symbols::heartBeat, "Health", Apps::SettingHealth},
          {Symbols::info, "System", Apps::SettingSystem},
        }};
        ScreenList<nScreens> screens;
      };
    }
  }
}
