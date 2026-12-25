#pragma once

#include <array>
#include <lvgl/lvgl.h>
#include "components/motor/MotorController.h"
#include "components/settings/Settings.h"
#include "displayapp/screens/Screen.h"

namespace Pinetime::Applications::Screens {
  class SettingHealth : public Screen {
  public:
    SettingHealth(Controllers::Settings& settingsController, Controllers::MotorController& motorController);
    ~SettingHealth() override;

    void OnEvent(lv_obj_t* obj, lv_event_t event);

  private:
    void RefreshUI();

    Controllers::Settings& settingsController;
    Controllers::MotorController& motorController;

    lv_obj_t* stepValLbl = nullptr;
    lv_obj_t* btnMinus = nullptr;
    lv_obj_t* btnPlus = nullptr;
    std::array<lv_obj_t*, 7> hrBtns {};
    std::array<lv_obj_t*, 7> hrLbls {};
  };
}
