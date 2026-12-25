#pragma once

#include <lvgl/lvgl.h>
#include "components/motor/MotorController.h"
#include "components/settings/Settings.h"
#include "displayapp/screens/Screen.h"

namespace Pinetime::Applications {
  class DisplayApp;
}

namespace Pinetime::Applications::Screens {
  class SettingUnitsTime : public Screen {
  public:
    SettingUnitsTime(DisplayApp* app, Controllers::Settings& settingsController, Controllers::MotorController& motorController);
    ~SettingUnitsTime() override;

    void OnButtonEvent(lv_obj_t* obj);

  private:
    void RefreshPills();

    DisplayApp* app;
    Controllers::Settings& settingsController;
    Controllers::MotorController& motorController;

    lv_obj_t* btn12h = nullptr;
    lv_obj_t* lbl12h = nullptr;
    lv_obj_t* btn24h = nullptr;
    lv_obj_t* lbl24h = nullptr;
    lv_obj_t* btnMetric = nullptr;
    lv_obj_t* lblMetric = nullptr;
    lv_obj_t* btnImperial = nullptr;
    lv_obj_t* lblImperial = nullptr;
    lv_obj_t* btnDateTime = nullptr;
  };
}
