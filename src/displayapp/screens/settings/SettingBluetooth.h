#pragma once

#include <cstdint>
#include <lvgl/lvgl.h>
#include "components/ble/HomeAssistantService.h"
#include "components/motor/MotorController.h"
#include "components/settings/Settings.h"
#include "displayapp/screens/Screen.h"

namespace Pinetime::Applications {
  class DisplayApp;
}

namespace Pinetime::Applications::Screens {
  class SettingBluetooth : public Screen {
  public:
    SettingBluetooth(DisplayApp* app,
                     Controllers::Settings& settingsController,
                     Controllers::HomeAssistantService& haService,
                     Controllers::MotorController& motorController);
    ~SettingBluetooth() override;

    void Refresh() override;
    void OnButtonEvent(lv_obj_t* obj);

  private:
    enum class LinkStatus : uint8_t { Unknown = 0, Disabled, Restarting, Connected, Advertising };

    void UpdateUI();

    DisplayApp* app;
    Controllers::Settings& settings;
    Controllers::HomeAssistantService& haService;
    Controllers::MotorController& motorController;

    lv_obj_t* statusCard = nullptr;
    lv_obj_t* statusDot = nullptr;
    lv_obj_t* statusTitle = nullptr;
    lv_obj_t* statusSub = nullptr;
    lv_obj_t* btnEnable = nullptr;
    lv_obj_t* lblEnable = nullptr;
    lv_obj_t* btnDisable = nullptr;
    lv_obj_t* lblDisable = nullptr;
    lv_obj_t* btnRestart = nullptr;
    lv_task_t* taskRefresh = nullptr;

    TickType_t restartTick = 0;
    bool restartPending = false;
    LinkStatus lastStatus = LinkStatus::Unknown;
    bool lastRadioEnabled = true;
  };
}
