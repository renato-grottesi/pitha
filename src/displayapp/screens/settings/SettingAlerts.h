#pragma once

#include <array>
#include <lvgl/lvgl.h>
#include "components/motor/MotorController.h"
#include "components/settings/Settings.h"
#include "displayapp/screens/Screen.h"

namespace Pinetime::Applications::Screens {
  class SettingAlerts : public Screen {
  public:
    SettingAlerts(Controllers::Settings& settingsController, Controllers::MotorController& motorController);
    ~SettingAlerts() override;

    void OnButtonEvent(lv_obj_t* obj);

  private:
    void RefreshUI();

    Controllers::Settings& settingsController;
    Controllers::MotorController& motorController;

    std::array<lv_obj_t*, 3> chimeBtns {};
    std::array<lv_obj_t*, 3> chimeLbls {};
    lv_obj_t* hapticBtn = nullptr;
    lv_obj_t* toggleTrack = nullptr;
    lv_obj_t* toggleKnob = nullptr;
  };
}
