#pragma once

#include <FreeRTOS.h>
#include <task.h>
#include <cstdint>
#include <lvgl/lvgl.h>
#include "displayapp/screens/Screen.h"
#include "components/ble/HomeAssistantService.h"
#include "components/motor/MotorController.h"

namespace Pinetime {
  namespace Applications {
    namespace Screens {
      class HomeAssistantTvRemote : public Screen {
      public:
        HomeAssistantTvRemote(Controllers::HomeAssistantService& haService, Controllers::MotorController& motorController);
        ~HomeAssistantTvRemote() override;

        void Refresh() override;
        lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
        void OnEvent(lv_obj_t* obj, lv_event_t event);

      private:
        void InvalidateCell(int8_t cell);

        Controllers::HomeAssistantService& haService;
        Controllers::MotorController& motorController;

        lv_obj_t* canvasObj = nullptr;
        lv_task_t* taskRefresh = nullptr;

        int8_t pressedCell = -1;
        bool morphShown = false;
        bool holdFired = false;
        uint16_t holdPermille = 0;
        TickType_t pressStartTick = 0;
      };
    }
  }
}
