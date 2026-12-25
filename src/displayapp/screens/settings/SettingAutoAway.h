#pragma once

#include <cstdint>
#include <lvgl/lvgl.h>
#include "components/ble/HomeAssistantService.h"
#include "components/motor/MotorController.h"
#include "displayapp/screens/Screen.h"

namespace Pinetime::Applications::Screens {
  class SettingAutoAway : public Screen {
  public:
    SettingAutoAway(Controllers::HomeAssistantService& haService, Controllers::MotorController& motorController);
    ~SettingAutoAway() override;

    void Refresh() override;
    void OnToggle();

  private:
    void UpdateUI();

    Controllers::HomeAssistantService& haService;
    Controllers::MotorController& motorController;

    lv_obj_t* titleLbl = nullptr;
    lv_obj_t* heroBtn = nullptr;
    lv_obj_t* stateLbl = nullptr;
    lv_obj_t* statusLbl = nullptr;
    lv_obj_t* toggleTrack = nullptr;
    lv_obj_t* toggleKnob = nullptr;
    lv_obj_t* infoHdrLbl = nullptr;
    lv_obj_t* infoLine1Lbl = nullptr;
    lv_obj_t* infoLine2Lbl = nullptr;
    lv_task_t* taskRefresh = nullptr;
    uint32_t lastVersion = 0;
  };
}
