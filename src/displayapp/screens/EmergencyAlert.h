#pragma once

#include <cstdint>
#include <FreeRTOS.h>
#include <lvgl/lvgl.h>

#include "components/ble/NotificationManager.h"
#include "displayapp/screens/Screen.h"
#include "systemtask/WakeLock.h"

namespace Pinetime {
  namespace Controllers {
    class BrightnessController;
    class HomeAssistantService;
    class MotorController;
  }

  namespace System {
    class SystemTask;
  }

  namespace Applications {
    namespace Screens {
      class EmergencyAlert : public Screen {
      public:
        EmergencyAlert(Controllers::NotificationManager& notificationManager,
                       Controllers::MotorController& motorController,
                       Controllers::BrightnessController& brightnessController,
                       Controllers::HomeAssistantService* haService,
                       System::SystemTask& systemTask);
        ~EmergencyAlert() override;

        void Refresh() override;
        bool OnTouchEvent(TouchEvents event) override;
        bool OnButtonPushed() override;

        void OnNewEmergencyNotification();
        void OnUiEvent(lv_obj_t* obj, lv_event_t event);

      private:
        void PullLatestNotification();
        enum class Stage : uint8_t {
          Alert = 0,   // Step 1/3: Strobing + max buzz -> Tap FALSE ALARM?
          Slider = 1,  // Step 2/3: Drag >> slider >= 90%
          Confirm = 2, // Step 3/3: Tap SEND FALSE ALARM button
          Sent = 3,    // Protocol sent confirmation toast
        };

        void EnterStage(Stage next);
        void BuildStageUi();

        Controllers::NotificationManager& notificationManager;
        Controllers::MotorController& motorController;
        Controllers::BrightnessController& brightnessController;
        Controllers::HomeAssistantService* haService;
        System::WakeLock wakeLock;

        Controllers::NotificationManager::Notification::Id notifId = 0;
        bool hasValidNotif = false;
        char titleBuf[28] {};
        char bodyBuf[84] {};

        Stage stage = Stage::Alert;
        bool strobePhase = false;
        TickType_t lastStrobeTick = 0;
        TickType_t stageDeadlineTick = 0;
        uint8_t lastShownRemSec = 0xFFu;

        lv_obj_t* outerFrame = nullptr;
        lv_obj_t* hazardCard = nullptr;
        lv_obj_t* lblCountdown = nullptr;
        lv_obj_t* sliderArm = nullptr;
        lv_obj_t* btnPrimary = nullptr;
        lv_obj_t* btnCancel = nullptr;

        lv_task_t* taskRefresh = nullptr;
      };
    }
  }
}
