#pragma once

#include <atomic>
#include <memory>

#include <FreeRTOS.h>
#include <queue.h>
#include <task.h>
#include <timers.h>
#include <heartratetask/HeartRateTask.h>
#include <components/settings/Settings.h>
#include <drivers/Bma421.h>
#include <drivers/PinMap.h>
#include <components/motion/MotionController.h>

#include "systemtask/SystemMonitor.h"
#include "components/ble/NimbleController.h"
#include "components/ble/NotificationManager.h"
#include "components/stopwatch/StopWatchController.h"
#include "components/alarm/AlarmController.h"
#include "components/fs/FS.h"
#include "touchhandler/TouchHandler.h"
#include "buttonhandler/ButtonHandler.h"
#include "buttonhandler/ButtonActions.h"

#ifdef PINETIME_IS_RECOVERY
  #include "displayapp/DisplayAppRecovery.h"
#else
  #include "components/settings/Settings.h"
  #include "components/calendar/CalendarController.h"
  #include "displayapp/DisplayApp.h"
#endif

#include "drivers/Watchdog.h"
#include "systemtask/Messages.h"

extern std::chrono::time_point<std::chrono::system_clock, std::chrono::nanoseconds> NoInit_BackUpTime;

namespace Pinetime {
  namespace Drivers {
    class Cst816S;
    class SpiMaster;
    class SpiNorFlash;
    class St7789;
    class TwiMaster;
    class Hrs3300;
  }

  namespace Controllers {
    class Battery;
    class TouchHandler;
    class ButtonHandler;
  }

  namespace System {
    class SystemTask {
    public:
      enum class SystemTaskState { Sleeping, Running, GoingToSleep, AODSleeping };
      SystemTask(Drivers::SpiMaster& spi,
                 Pinetime::Drivers::SpiNorFlash& spiNorFlash,
                 Drivers::TwiMaster& twiMaster,
                 Drivers::Cst816S& touchPanel,
                 Controllers::Battery& batteryController,
                 Controllers::Ble& bleController,
                 Controllers::DateTime& dateTimeController,
                 Controllers::StopWatchController& stopWatchController,
                 Controllers::AlarmController& alarmController,
                 Drivers::Watchdog& watchdog,
                 Pinetime::Controllers::NotificationManager& notificationManager,
                 Pinetime::Drivers::Hrs3300& heartRateSensor,
                 Pinetime::Controllers::MotionController& motionController,
                 Pinetime::Drivers::Bma421& motionSensor,
                 Controllers::Settings& settingsController,
                 Pinetime::Controllers::HeartRateController& heartRateController,
                 Pinetime::Applications::DisplayApp& displayApp,
                 Pinetime::Applications::HeartRateTask& heartRateApp,
                 Pinetime::Controllers::FS& fs,
                 Pinetime::Controllers::TouchHandler& touchHandler,
                 Pinetime::Controllers::ButtonHandler& buttonHandler);

      void Start();
      void PushMessage(Messages msg);

      bool IsSleepDisabled() {
        return wakeLocksHeld > 0;
      }

      Pinetime::Controllers::NimbleController& nimble() {
        return nimbleController;
      };

      Pinetime::Controllers::NotificationManager& GetNotificationManager() {
        return notificationManager;
      };

      Pinetime::Controllers::Settings& GetSettings() {
        return settingsController;
      };

      bool IsSleeping() const {
        return state != SystemTaskState::Running;
      }

      bool IsFsReady() const {
        return state == SystemTaskState::Running || fsFlashAwake.load(std::memory_order_acquire);
      }

      void SetLucidSleepActive(bool active) {
        lucidSleepActive.store(active, std::memory_order_release);
      }

      void SetCalendarTransferActive(bool active) {
#ifndef PINETIME_IS_RECOVERY
        calendarController.SetTransferInProgress(active);
#else
        (void) active;
#endif
      }

      void MarkCalendarDirty() {
#ifndef PINETIME_IS_RECOVERY
        calendarDirty.store(true, std::memory_order_release);
#endif
      }

      void MarkUvDirty() {
#ifndef PINETIME_IS_RECOVERY
        uvDirty.store(true, std::memory_order_release);
#endif
      }

      uint8_t GetCurrentUvTenths() const;

    private:
      TaskHandle_t taskHandle;

      Pinetime::Drivers::SpiMaster& spi;
      Pinetime::Drivers::SpiNorFlash& spiNorFlash;
      Pinetime::Drivers::TwiMaster& twiMaster;
      Pinetime::Drivers::Cst816S& touchPanel;
      Pinetime::Controllers::Battery& batteryController;

      Pinetime::Controllers::Ble& bleController;
      Pinetime::Controllers::DateTime& dateTimeController;
      Pinetime::Controllers::StopWatchController& stopWatchController;
      Pinetime::Controllers::AlarmController& alarmController;
      QueueHandle_t systemTasksMsgQueue;
      Pinetime::Drivers::Watchdog& watchdog;
      Pinetime::Controllers::NotificationManager& notificationManager;
      Pinetime::Drivers::Hrs3300& heartRateSensor;
      Pinetime::Drivers::Bma421& motionSensor;
      Pinetime::Controllers::Settings& settingsController;
      Pinetime::Controllers::HeartRateController& heartRateController;
      Pinetime::Controllers::MotionController& motionController;

      Pinetime::Applications::DisplayApp& displayApp;
      Pinetime::Applications::HeartRateTask& heartRateApp;
      Pinetime::Controllers::FS& fs;
      Pinetime::Controllers::TouchHandler& touchHandler;
      Pinetime::Controllers::ButtonHandler& buttonHandler;
      Pinetime::Controllers::NimbleController nimbleController;

      static void Process(void* instance);
      void Work();
      TimerHandle_t measureBatteryTimer;
      uint8_t wakeLocksHeld = 0;
      uint8_t fsTransferDepth = 0;
      std::atomic<bool> fsFlashAwake {false};
      std::atomic<bool> lucidSleepActive {false};
      SystemTaskState state = SystemTaskState::Running;

      void HandleButtonAction(Controllers::ButtonActions action);
      bool fastWakeUpDone = false;

      void GoToRunning();
      void GoToSleep();
      void UpdateMotion();
#ifndef PINETIME_IS_RECOVERY
      Pinetime::Controllers::CalendarController calendarController;
      std::atomic<bool> calendarDirty {false};
      uint8_t lastCalCheckMinute = 0xFF;

      uint32_t CurrentLocalEpoch() const;
      void ReloadCalendarWithSpiGuard();
      void CheckCalendarReminders();

      std::atomic<bool> uvDirty {false};
      uint32_t uvTodayEpochDay = 0;
      uint8_t uvHourlyTenths[48] {};
      uint8_t uvDisconnectedMinutes = 0;
      uint8_t uvConnectedMinutes = 0;
      bool uvCacheValid = false;
      bool uvAlertFiredForDisconnect = false;
      void ReloadUvWithSpiGuard();
      void CheckUvOutdoorAlert();

      uint32_t CurrentStepsEpochDay() const;
      void LoadSteps();
      void SaveSteps(bool force);
      void ReconcileStepsDate();

      uint32_t savedStepsEpochDay = 0;
      uint32_t lastSavedToday = 0;
      uint32_t lastSavedYesterday = 0;
      TickType_t lastStepsSaveTick = 0;
#endif
      static constexpr TickType_t batteryMeasurementPeriod = pdMS_TO_TICKS(10 * 60 * 1000);

      SystemMonitor monitor;
    };
  }
}
