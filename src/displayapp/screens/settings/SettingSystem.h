#pragma once

#include <array>
#include <lvgl/lvgl.h>
#include "components/battery/BatteryController.h"
#include "components/firmwarevalidator/FirmwareValidator.h"
#include "components/motor/MotorController.h"
#include "components/settings/Settings.h"
#include "displayapp/screens/Screen.h"

namespace Pinetime::Applications {
  class DisplayApp;
}

namespace Pinetime::Applications::Screens {
  class SettingSystem : public Screen {
  public:
    SettingSystem(DisplayApp* app,
                  Controllers::Settings& settingsController,
                  const Controllers::Battery& batteryController,
                  Controllers::FirmwareValidator& validator,
                  Controllers::MotorController& motorController);
    ~SettingSystem() override;

    void OnButtonEvent(lv_obj_t* obj);

  private:
    DisplayApp* app;
    Controllers::MotorController& motorController;
    std::array<lv_obj_t*, 4> tileBtns {};
  };
}
