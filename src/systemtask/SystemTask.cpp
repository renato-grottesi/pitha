#include "systemtask/SystemTask.h"
#include <hal/nrf_rtc.h>
#include <libraries/gpiote/app_gpiote.h>
#include <libraries/log/nrf_log.h>
#include "BootloaderVersion.h"
#include "components/battery/BatteryController.h"
#include "components/ble/BleController.h"
#include "displayapp/TouchEvents.h"
#include "drivers/Cst816s.h"
#include "drivers/St7789.h"
#include "drivers/InternalFlash.h"
#include "drivers/SpiMaster.h"
#include "drivers/SpiNorFlash.h"
#include "drivers/TwiMaster.h"
#include "drivers/Hrs3300.h"
#include "drivers/PinMap.h"
#include "main.h"
#include "BootErrors.h"
#ifndef PINETIME_IS_RECOVERY
  #include "displayapp/screens/UvIndex.h"
#endif

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <memory>

using namespace Pinetime::System;

namespace {
  inline bool in_isr() {
    return (SCB->ICSR & SCB_ICSR_VECTACTIVE_Msk) != 0;
  }

#ifndef PINETIME_IS_RECOVERY
  constexpr const char* kStepsSavePath = "/steps.dat";
  constexpr uint32_t kStepsSaveMagic = 0x53545031u; // "STP1"

  struct StepsSaveData {
    uint32_t magic;
    uint32_t epochDay;
    uint32_t today;
    uint32_t yesterday;
    uint32_t checksum;
  };

  uint32_t StepsChecksum(const StepsSaveData& d) {
    uint32_t h = 2166136261u;
    const auto* b = reinterpret_cast<const uint8_t*>(&d);
    for (size_t i = 0; i < offsetof(StepsSaveData, checksum); ++i) {
      h ^= b[i];
      h *= 16777619u;
    }
    return h;
  }
#endif
}

void MeasureBatteryTimerCallback(TimerHandle_t xTimer) {
  auto* sysTask = static_cast<SystemTask*>(pvTimerGetTimerID(xTimer));
  sysTask->PushMessage(Pinetime::System::Messages::MeasureBatteryTimerExpired);
}

SystemTask::SystemTask(Drivers::SpiMaster& spi,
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
                       Pinetime::Controllers::ButtonHandler& buttonHandler)
  : spi {spi},
    spiNorFlash {spiNorFlash},
    twiMaster {twiMaster},
    touchPanel {touchPanel},
    batteryController {batteryController},
    bleController {bleController},
    dateTimeController {dateTimeController},
    stopWatchController {stopWatchController},
    alarmController {alarmController},
    watchdog {watchdog},
    notificationManager {notificationManager},
    heartRateSensor {heartRateSensor},
    motionSensor {motionSensor},
    settingsController {settingsController},
    heartRateController {heartRateController},
    motionController {motionController},
    displayApp {displayApp},
    heartRateApp(heartRateApp),
    fs {fs},
    touchHandler {touchHandler},
    buttonHandler {buttonHandler},
    nimbleController(*this,
                     bleController,
                     dateTimeController,
                     notificationManager,
                     batteryController,
                     spiNorFlash,
                     heartRateController,
                     motionController,
                     fs)
#ifndef PINETIME_IS_RECOVERY
    ,
    calendarController {fs}
#endif
{
}

void SystemTask::Start() {
  systemTasksMsgQueue = xQueueCreate(10, 1);
  if (pdPASS != xTaskCreate(SystemTask::Process, "MAIN", 600, this, 1, &taskHandle)) {
    APP_ERROR_HANDLER(NRF_ERROR_NO_MEM);
  }
}

void SystemTask::Process(void* instance) {
  auto* app = static_cast<SystemTask*>(instance);
  NRF_LOG_INFO("systemtask task started!");
  app->Work();
}

void SystemTask::Work() {
  BootErrors bootError = BootErrors::None;

  watchdog.Setup(7, Drivers::Watchdog::SleepBehaviour::Run, Drivers::Watchdog::HaltBehaviour::Pause);
  watchdog.Start();
  NRF_LOG_INFO("Last reset reason : %s", Pinetime::Drivers::ResetReasonToString(watchdog.GetResetReason()));
  if (!nrfx_gpiote_is_init()) {
    nrfx_gpiote_init();
  }

  spi.Init();
  spiNorFlash.Init();
  spiNorFlash.Wakeup();

  fs.Init();

  nimbleController.Init();

  twiMaster.Init();
  /*
   * TODO We disable this warning message until we ensure it won't be displayed
   * on legitimate PineTime equipped with a compatible touch controller.
   * (some users reported false positive). See https://github.com/InfiniTimeOrg/InfiniTime/issues/763
  if (!touchPanel.Init()) {
    bootError = BootErrors::TouchController;
  }
   */
  touchPanel.Init();
  dateTimeController.Register(this);
  batteryController.Register(this);
  motionSensor.SoftReset();
  alarmController.Init(this);

  // Reset the TWI device because the motion sensor chip most probably crashed it...
  twiMaster.Sleep();
  twiMaster.Init();

  motionSensor.Init();
  motionController.Init(motionSensor.DeviceType());
#ifndef PINETIME_IS_RECOVERY
  LoadSteps();
#endif
  settingsController.Init();
#ifndef PINETIME_IS_RECOVERY
  calendarController.Init();
  calendarController.ReloadFromFlash(CurrentLocalEpoch());
  ReloadUvWithSpiGuard();
#endif

  displayApp.Register(this);
  displayApp.Register(&nimbleController.weather());
  displayApp.Register(&nimbleController.homeAssistant());
#ifndef PINETIME_IS_RECOVERY
  displayApp.Register(&calendarController);
#endif
  displayApp.Start(bootError);

  heartRateSensor.Init();
  heartRateSensor.Disable();
  heartRateApp.Start();

  buttonHandler.Init(this);

  // Setup Interrupts
  nrfx_gpiote_in_config_t pinConfig;
  pinConfig.skip_gpio_setup = false;
  pinConfig.hi_accuracy = false;
  pinConfig.is_watcher = false;

  // Button
  nrf_gpio_cfg_output(PinMap::ButtonEnable);
  nrf_gpio_pin_set(PinMap::ButtonEnable);
  pinConfig.sense = NRF_GPIOTE_POLARITY_TOGGLE;
  pinConfig.pull = NRF_GPIO_PIN_PULLDOWN;
  nrfx_gpiote_in_init(PinMap::Button, &pinConfig, nrfx_gpiote_evt_handler);
  nrfx_gpiote_in_event_enable(PinMap::Button, true);

  // Touchscreen
  pinConfig.sense = NRF_GPIOTE_POLARITY_HITOLO;
  pinConfig.pull = NRF_GPIO_PIN_PULLUP;
  nrfx_gpiote_in_init(PinMap::Cst816sIrq, &pinConfig, nrfx_gpiote_evt_handler);
  nrfx_gpiote_in_event_enable(PinMap::Cst816sIrq, true);

  // Power present
  pinConfig.sense = NRF_GPIOTE_POLARITY_TOGGLE;
  pinConfig.pull = NRF_GPIO_PIN_NOPULL;
  nrfx_gpiote_in_init(PinMap::PowerPresent, &pinConfig, nrfx_gpiote_evt_handler);
  nrfx_gpiote_in_event_enable(PinMap::PowerPresent, true);

  batteryController.MeasureVoltage();

  measureBatteryTimer = xTimerCreate("measureBattery", batteryMeasurementPeriod, pdTRUE, this, MeasureBatteryTimerCallback);
  xTimerStart(measureBatteryTimer, portMAX_DELAY);

  constexpr TickType_t stateUpdatePeriod = pdMS_TO_TICKS(100);
  // Stores when the state (motion, watchdog, time persistence etc) was last updated
  // If there are many events being received by the message queue, this prevents
  // having to update motion etc after every single event, which is bad
  // for efficiency and for motion wake algorithms which expect motion readings
  // to be 100ms apart
  TickType_t lastStateUpdate = xTaskGetTickCount() - stateUpdatePeriod; // Force immediate run
  TickType_t elapsed;

#pragma clang diagnostic push
#pragma ide diagnostic ignored "EndlessLoop"
  while (true) {
    Messages msg;

    elapsed = xTaskGetTickCount() - lastStateUpdate;
    TickType_t waitTime;
    if (elapsed >= stateUpdatePeriod) {
      waitTime = 0;
    } else {
      waitTime = stateUpdatePeriod - elapsed;
    }
    if (xQueueReceive(systemTasksMsgQueue, &msg, waitTime) == pdTRUE) {
      switch (msg) {
        case Messages::EnableSleeping:
          wakeLocksHeld--;
          break;
        case Messages::DisableSleeping:
          GoToRunning();
          wakeLocksHeld++;
          break;
        case Messages::GoToRunning:
          GoToRunning();
          break;
        case Messages::GoToSleep:
          GoToSleep();
          break;
        case Messages::OnNewTime:
          if (alarmController.IsEnabled()) {
            alarmController.ScheduleAlarm();
          }
#ifndef PINETIME_IS_RECOVERY
          ReconcileStepsDate();
          ReloadCalendarWithSpiGuard();
          lastCalCheckMinute = 0xFF;
#endif
          break;
        case Messages::OnNewNotification: {
          const bool isEmergency =
            (notificationManager.GetLastNotification().category ==
             Pinetime::Controllers::NotificationManager::Categories::HighProriotyAlert);
          if (isEmergency || settingsController.GetNotificationStatus() == Pinetime::Controllers::Settings::Notification::On) {
            if (IsSleeping()) {
              GoToRunning();
            }
            displayApp.PushMessage(Pinetime::Applications::Display::Messages::NewNotification);
          }
          break;
        }
        case Messages::SetOffAlarm:
          GoToRunning();
          displayApp.PushMessage(Pinetime::Applications::Display::Messages::AlarmTriggered);
          break;
        case Messages::BleConnected:
#ifndef PINETIME_IS_RECOVERY
          uvDisconnectedMinutes = 0;
#endif
          displayApp.PushMessage(Pinetime::Applications::Display::Messages::NotifyDeviceActivity);
          break;
        case Messages::BleFirmwareUpdateStarted:
          GoToRunning();
          wakeLocksHeld++;
          displayApp.PushMessage(Pinetime::Applications::Display::Messages::BleFirmwareUpdateStarted);
          break;
        case Messages::BleFirmwareUpdateFinished:
          if (bleController.State() == Pinetime::Controllers::Ble::FirmwareUpdateStates::Validated) {
#ifndef PINETIME_IS_RECOVERY
            SaveSteps(true);
#endif
            NVIC_SystemReset();
          }
          wakeLocksHeld--;
          break;
        case Messages::StartFileTransfer:
          NRF_LOG_INFO("[systemtask] FS Started");
          wakeLocksHeld++;
          fsTransferDepth++;
          if (state == SystemTaskState::Sleeping && !fsFlashAwake.load(std::memory_order_relaxed)) {
            spi.Wakeup();
            spiNorFlash.Wakeup();
            fsFlashAwake.store(true, std::memory_order_release);
          }
          break;
        case Messages::StopFileTransfer:
          NRF_LOG_INFO("[systemtask] FS Stopped");
          if (wakeLocksHeld > 0) {
            wakeLocksHeld--;
          }
          if (fsTransferDepth > 0) {
            fsTransferDepth--;
          }
#ifndef PINETIME_IS_RECOVERY
          if (fsTransferDepth == 0 && calendarDirty.exchange(false, std::memory_order_acq_rel)) {
            ReloadCalendarWithSpiGuard();
            lastCalCheckMinute = 0xFF;
          }
          if (fsTransferDepth == 0 && uvDirty.exchange(false, std::memory_order_acq_rel)) {
            ReloadUvWithSpiGuard();
          }
#endif
          if (fsTransferDepth == 0 && fsFlashAwake.load(std::memory_order_relaxed)) {
            fsFlashAwake.store(false, std::memory_order_release);
            if (state == SystemTaskState::Sleeping) {
              if (BootloaderVersion::IsValid()) {
                spiNorFlash.Sleep();
              }
              spi.Sleep();
            }
          }
          break;
        case Messages::OnTouchEvent:
          // Finish immediately if no new events
          if (!touchHandler.ProcessTouchInfo(touchPanel.GetTouchInfo())) {
            break;
          }
          if (state == SystemTaskState::Running) {
            displayApp.PushMessage(Pinetime::Applications::Display::Messages::TouchEvent);
          } else {
            // If asleep, check for touch panel wake triggers
            auto gesture = touchHandler.GestureGet();
            if (settingsController.GetNotificationStatus() != Controllers::Settings::Notification::Sleep &&
                gesture != Pinetime::Applications::TouchEvents::None &&
                ((gesture == Pinetime::Applications::TouchEvents::DoubleTap &&
                  settingsController.isWakeUpModeOn(Pinetime::Controllers::Settings::WakeUpMode::DoubleTap)) ||
                 (gesture == Pinetime::Applications::TouchEvents::Tap &&
                  settingsController.isWakeUpModeOn(Pinetime::Controllers::Settings::WakeUpMode::SingleTap)))) {
              GoToRunning();
            }
          }
          break;
        case Messages::HandleButtonEvent: {
          Controllers::ButtonActions action = Controllers::ButtonActions::None;
          if (nrf_gpio_pin_read(Pinetime::PinMap::Button) == 0) {
            action = buttonHandler.HandleEvent(Controllers::ButtonHandler::Events::Release);
          } else {
            action = buttonHandler.HandleEvent(Controllers::ButtonHandler::Events::Press);
            // Fast wakeup while sleeping, except during Lucid sleep tracking where double-pressing
            // the button starts a 4m meditation in the dark without waking the screen.
            if (IsSleeping() && !lucidSleepActive.load(std::memory_order_acquire)) {
              fastWakeUpDone = true;
              GoToRunning();
              break;
            }
          }
          HandleButtonAction(action);
        } break;
        case Messages::HandleButtonTimerEvent: {
          auto action = buttonHandler.HandleEvent(Controllers::ButtonHandler::Events::Timer);
          HandleButtonAction(action);
        } break;
        case Messages::OnDisplayTaskSleeping:
        case Messages::OnDisplayTaskAOD:
          // The state was set to GoingToSleep when GoToSleep() was called
          // If the state is no longer GoingToSleep, we have since transitioned back to Running
          // In this case absorb the OnDisplayTaskSleeping/AOD
          // as DisplayApp is about to receive GoToRunning
          if (state != SystemTaskState::GoingToSleep) {
            break;
          }

          // Must keep SPI and flash awake when still updating the display for always on
          // or while a silent FSService read is active.
          if (msg == Messages::OnDisplayTaskSleeping) {
            if (fsTransferDepth == 0) {
              if (BootloaderVersion::IsValid()) {
                // First versions of the bootloader do not expose their version and cannot initialize the SPI NOR FLASH
                // if it's in sleep mode. Avoid bricked device by disabling sleep mode on these versions.
                spiNorFlash.Sleep();
              }
              spi.Sleep();
            } else {
              fsFlashAwake.store(true, std::memory_order_release);
            }
          }

          // Double Tap needs the touch screen to be in normal mode
          if (!settingsController.isWakeUpModeOn(Pinetime::Controllers::Settings::WakeUpMode::DoubleTap)) {
            touchPanel.Sleep();
          }

          if (msg == Messages::OnDisplayTaskSleeping) {
            state = SystemTaskState::Sleeping;
          } else {
            state = SystemTaskState::AODSleeping;
          }
          break;
        case Messages::OnNewDay:
          motionSensor.ResetStepCounter();
          motionController.AdvanceDay();
#ifndef PINETIME_IS_RECOVERY
          savedStepsEpochDay = CurrentStepsEpochDay();
          SaveSteps(true);
#endif
          break;
        case Messages::OnNewHour:
#ifndef PINETIME_IS_RECOVERY
          if (!bleController.IsFirmwareUpdating()) {
            displayApp.PushMessage(Pinetime::Applications::Display::Messages::PetHourlyTick);
          }
#endif
          using Pinetime::Controllers::AlarmController;
          if (settingsController.GetNotificationStatus() != Controllers::Settings::Notification::Sleep &&
              settingsController.GetChimeOption() == Controllers::Settings::ChimesOption::Hours && !alarmController.IsAlerting()) {
            GoToRunning();
            displayApp.PushMessage(Pinetime::Applications::Display::Messages::Chime);
          }
          break;
        case Messages::OnNewHalfHour:
#ifndef PINETIME_IS_RECOVERY
          if (!bleController.IsFirmwareUpdating()) {
            displayApp.PushMessage(Pinetime::Applications::Display::Messages::PetHourlyTick);
          }
#endif
          using Pinetime::Controllers::AlarmController;
          if (settingsController.GetNotificationStatus() != Controllers::Settings::Notification::Sleep &&
              settingsController.GetChimeOption() == Controllers::Settings::ChimesOption::HalfHours && !alarmController.IsAlerting()) {
            GoToRunning();
            displayApp.PushMessage(Pinetime::Applications::Display::Messages::Chime);
          }
          break;
        case Messages::OnChargingEvent:
          batteryController.ReadPowerState();
          GoToRunning();
          break;
        case Messages::MeasureBatteryTimerExpired:
          batteryController.MeasureVoltage();
          break;
        case Messages::BatteryPercentageUpdated:
          nimbleController.NotifyBatteryLevel(batteryController.PercentRemaining());
          break;
        case Messages::OnPairing:
          GoToRunning();
          displayApp.PushMessage(Pinetime::Applications::Display::Messages::ShowPairingKey);
          break;
        case Messages::BleRadioEnableToggle:
          if (settingsController.GetBleRadioEnabled()) {
            nimbleController.EnableRadio();
          } else {
            nimbleController.DisableRadio();
          }
          break;
        default:
          break;
      }
    }
    elapsed = xTaskGetTickCount() - lastStateUpdate;
    if (elapsed >= stateUpdatePeriod) {
      UpdateMotion();
      monitor.Process();
      NoInit_BackUpTime = dateTimeController.CurrentDateTime();
#ifndef PINETIME_IS_RECOVERY
      if (!bleController.IsFirmwareUpdating() && dateTimeController.Year() >= 2024) {
        const uint8_t curMinute = dateTimeController.Minutes();
        if (curMinute != lastCalCheckMinute) {
          lastCalCheckMinute = curMinute;
          CheckCalendarReminders();
          CheckUvOutdoorAlert();
        }
      }
#endif
      if (nrf_gpio_pin_read(PinMap::Button) == 0) {
        watchdog.Reload();
      }
      lastStateUpdate = xTaskGetTickCount();
    }
  }
#pragma clang diagnostic pop
}

void SystemTask::GoToRunning() {
  if (state == SystemTaskState::Running) {
    return;
  }
  if (state == SystemTaskState::Sleeping || state == SystemTaskState::AODSleeping) {
    // SPI only switched off when entering Sleeping, not AOD or GoingToSleep
    if (state == SystemTaskState::Sleeping) {
      if (!fsFlashAwake.load(std::memory_order_relaxed)) {
        spi.Wakeup();
        spiNorFlash.Wakeup();
      } else {
        fsFlashAwake.store(false, std::memory_order_release);
      }
    }

    // Double Tap needs the touch screen to be in normal mode (also kept awake during Lucid sleep tracking)
    if (!settingsController.isWakeUpModeOn(Pinetime::Controllers::Settings::WakeUpMode::DoubleTap) &&
        !lucidSleepActive.load(std::memory_order_acquire)) {
      touchPanel.Wakeup();
    }
  }

  displayApp.PushMessage(Pinetime::Applications::Display::Messages::GoToRunning);
  heartRateApp.PushMessage(Pinetime::Applications::HeartRateTask::Messages::WakeUp);

  if (bleController.IsRadioEnabled() && !bleController.IsConnected()) {
    nimbleController.RestartFastAdv();
  }

  state = SystemTaskState::Running;
};

void SystemTask::GoToSleep() {
  if (IsSleeping()) {
    return;
  }
  if (IsSleepDisabled()) {
    return;
  }
  NRF_LOG_INFO("[systemtask] Going to sleep");
#ifndef PINETIME_IS_RECOVERY
  SaveSteps(false);
#endif
  if (settingsController.GetAlwaysOnDisplay()) {
    displayApp.PushMessage(Pinetime::Applications::Display::Messages::GoToAOD);
  } else {
    displayApp.PushMessage(Pinetime::Applications::Display::Messages::GoToSleep);
  }
  heartRateApp.PushMessage(Pinetime::Applications::HeartRateTask::Messages::GoToSleep);

  state = SystemTaskState::GoingToSleep;
};

void SystemTask::UpdateMotion() {
  // Unconditionally update motion
  // Reading steps/motion characteristics must return up to date information even when not subscribed to notifications

  auto motionValues = motionSensor.Process();

  motionController.Update(motionValues.x, motionValues.y, motionValues.z, motionValues.steps);

#ifndef PINETIME_IS_RECOVERY
  const uint32_t curSteps = motionController.NbSteps();
  if (!bleController.IsFirmwareUpdating() && curSteps != lastSavedToday) {
    const uint32_t stepDelta = (curSteps > lastSavedToday) ? (curSteps - lastSavedToday) : lastSavedToday;
    const bool sleeping = (state == SystemTaskState::Sleeping);
    const uint32_t minDelta = sleeping ? 100u : 25u;
    const TickType_t minInterval = sleeping ? pdMS_TO_TICKS(300000) : pdMS_TO_TICKS(60000);
    if (stepDelta >= minDelta || (xTaskGetTickCount() - lastStepsSaveTick) >= minInterval) {
      SaveSteps(false);
    }
  }
#endif

  if (settingsController.GetNotificationStatus() != Controllers::Settings::Notification::Sleep) {
    if ((settingsController.isWakeUpModeOn(Pinetime::Controllers::Settings::WakeUpMode::RaiseWrist) &&
         motionController.ShouldRaiseWake()) ||
        (settingsController.isWakeUpModeOn(Pinetime::Controllers::Settings::WakeUpMode::Shake) &&
         motionController.CurrentShakeSpeed() > settingsController.GetShakeThreshold())) {
      GoToRunning();
    } else if (settingsController.isWakeUpModeOn(Pinetime::Controllers::Settings::WakeUpMode::LowerWrist) &&
               state == SystemTaskState::Running && motionController.ShouldLowerSleep()) {
      GoToSleep();
    }
  }
}

void SystemTask::HandleButtonAction(Controllers::ButtonActions action) {
  using Actions = Controllers::ButtonActions;

  if (IsSleeping()) {
#ifndef PINETIME_IS_RECOVERY
    if (lucidSleepActive.load(std::memory_order_acquire)) {
      if (action == Actions::None) {
        return;
      }
      if (action == Actions::DoubleClick) {
        fastWakeUpDone = false;
        displayApp.PushMessage(Applications::Display::Messages::StartSleepMeditation);
        return;
      }
      fastWakeUpDone = false;
      GoToRunning();
    }
#endif
    return;
  }

  displayApp.PushMessage(Pinetime::Applications::Display::Messages::NotifyDeviceActivity);

  switch (action) {
    case Actions::Click:
      // If the first action after fast wakeup is a click, it should be ignored.
      if (!fastWakeUpDone) {
        displayApp.PushMessage(Applications::Display::Messages::ButtonPushed);
      }
      break;
    case Actions::DoubleClick:
      displayApp.PushMessage(Applications::Display::Messages::ButtonDoubleClicked);
      break;
    case Actions::LongPress:
      displayApp.PushMessage(Applications::Display::Messages::ButtonLongPressed);
      break;
    case Actions::LongerPress:
      displayApp.PushMessage(Applications::Display::Messages::ButtonLongerPressed);
      break;
    default:
      return;
  }

  fastWakeUpDone = false;
}

#ifndef PINETIME_IS_RECOVERY
uint32_t SystemTask::CurrentLocalEpoch() const {
  if (dateTimeController.Year() < 2024) {
    return 0;
  }
  const auto secs = std::chrono::duration_cast<std::chrono::seconds>(NoInit_BackUpTime.time_since_epoch()).count();
  if (secs > 0) {
    return static_cast<uint32_t>(secs);
  }
  const uint32_t day = CurrentStepsEpochDay();
  if (day == 0) {
    return 0;
  }
  return day * 86400u + static_cast<uint32_t>(dateTimeController.Hours()) * 3600u +
         static_cast<uint32_t>(dateTimeController.Minutes()) * 60u + static_cast<uint32_t>(dateTimeController.Seconds());
}

void SystemTask::ReloadCalendarWithSpiGuard() {
  const bool needWakeSpi = (state == SystemTaskState::Sleeping && !fsFlashAwake.load(std::memory_order_relaxed));
  if (needWakeSpi) {
    spi.Wakeup();
    spiNorFlash.Wakeup();
  }
  calendarController.ReloadFromFlash(CurrentLocalEpoch());
  if (needWakeSpi) {
    if (BootloaderVersion::IsValid()) {
      spiNorFlash.Sleep();
    }
    spi.Sleep();
  }
}

void SystemTask::CheckCalendarReminders() {
  const uint32_t nowEpoch = CurrentLocalEpoch();
  if (nowEpoch == 0) {
    return;
  }
  if (calendarController.NeedsDiskRefill()) {
    ReloadCalendarWithSpiGuard();
  }
  const bool h12 = (settingsController.GetClockType() == Controllers::Settings::ClockType::H12);
  if (calendarController.CheckReminders(nowEpoch, h12, notificationManager)) {
    if (settingsController.GetNotificationStatus() == Pinetime::Controllers::Settings::Notification::On &&
        !lucidSleepActive.load(std::memory_order_acquire)) {
      if (IsSleeping()) {
        GoToRunning();
      }
      displayApp.PushMessage(Pinetime::Applications::Display::Messages::NewNotification);
    }
  }
  if (calendarController.NeedsDiskRefill()) {
    ReloadCalendarWithSpiGuard();
  }
}

__attribute__((optimize("Os"))) void SystemTask::ReloadUvWithSpiGuard() {
  using Pinetime::Applications::Screens::UvIndex;
  const bool needWakeSpi = (state == SystemTaskState::Sleeping && !fsFlashAwake.load(std::memory_order_relaxed));
  if (needWakeSpi) {
    spi.Wakeup();
    spiNorFlash.Wakeup();
  }

  UvIndex::UvFile candidate {};
  bool ok = false;
  lfs_file_t file {};
  if (fs.FileOpen(&file, UvIndex::kUvPath, LFS_O_RDONLY) == LFS_ERR_OK) {
    const int n = fs.FileRead(&file, reinterpret_cast<uint8_t*>(&candidate), sizeof(candidate));
    fs.FileClose(&file);
    if (n == static_cast<int>(sizeof(candidate)) && candidate.hdr.magic == UvIndex::kUvMagic &&
        candidate.hdr.version == UvIndex::kUvVersion) {
      const uint32_t crc = Controllers::CalendarController::Crc32Update(
        0u, reinterpret_cast<const uint8_t*>(&candidate.data), sizeof(candidate.data));
      if (crc == candidate.hdr.payloadCrc32) {
        uvTodayEpochDay = candidate.hdr.todayEpochDay;
        std::memcpy(uvHourlyTenths, candidate.data.uvTenths, sizeof(uvHourlyTenths));
        uvCacheValid = true;
        ok = true;
      }
    }
  }
  if (!ok && !uvCacheValid) {
    std::memset(uvHourlyTenths, UvIndex::kUnavailableU8, sizeof(uvHourlyTenths));
  }

  if (needWakeSpi) {
    if (BootloaderVersion::IsValid()) {
      spiNorFlash.Sleep();
    }
    spi.Sleep();
  }
}

__attribute__((optimize("Os"))) void SystemTask::CheckUvOutdoorAlert() {
  using Pinetime::Applications::Screens::UvIndex;

  if (bleController.IsConnected()) {
    uvDisconnectedMinutes = 0;
    if (uvConnectedMinutes < 255u) {
      ++uvConnectedMinutes;
    }
    // Re-arm once genuinely back home on BLE (>= 2 min connected, ignoring brief fringe reconnects)
    if (uvConnectedMinutes >= 2u) {
      uvAlertFiredForDisconnect = false;
    }
    return;
  }

  uvConnectedMinutes = 0;
  if (uvDisconnectedMinutes < 255u) {
    ++uvDisconnectedMinutes;
  }
  // Wait ~2-3 min after BT loss (avoids brief indoor BLE blips) and fire at most once per BT interruption
  if (uvDisconnectedMinutes < 3u || uvAlertFiredForDisconnect || !uvCacheValid) {
    return;
  }

  const uint32_t curDay = CurrentStepsEpochDay();
  if (curDay == 0u) {
    return;
  }
  uint8_t dayBase = 0u;
  if (curDay == uvTodayEpochDay) {
    dayBase = 0u;
  } else if (curDay == uvTodayEpochDay + 1u) {
    dayBase = 24u;
  } else {
    return;
  }

  const uint8_t curH = static_cast<uint8_t>(dateTimeController.Hours() % 24u);
  const uint8_t curUv = uvHourlyTenths[dayBase + curH];
  if (curUv == UvIndex::kUnavailableU8 || curUv < UvIndex::kAlertThresholdTenths) {
    return;
  }

  uvAlertFiredForDisconnect = true;

  uint8_t firstHigh = curH;
  uint8_t lastHigh = curH;
  uint8_t peakUv = curUv;
  bool foundFirst = false;
  for (uint8_t h = curH; h < 24u; ++h) {
    const uint8_t u = uvHourlyTenths[dayBase + h];
    if (u == UvIndex::kUnavailableU8) {
      continue;
    }
    if (u > peakUv) {
      peakUv = u;
    }
    if (u >= UvIndex::kAlertThresholdTenths) {
      if (!foundFirst) {
        firstHigh = h;
        foundFirst = true;
      }
      lastHigh = h;
    }
  }

  const char* sev = (curUv >= 80u) ? "Extreme" : ((curUv >= 60u) ? "High" : "Mod");
  char titleBuf[28];
  std::snprintf(titleBuf,
                sizeof(titleBuf),
                "UV %u.%u (%s)",
                static_cast<unsigned>(curUv / 10u),
                static_cast<unsigned>(curUv % 10u),
                sev);

  char bodyBuf[56];
  std::snprintf(bodyBuf,
                sizeof(bodyBuf),
                "Sun %02u:00-%02u:00\nPeak UV %u.%u",
                static_cast<unsigned>(firstHigh),
                static_cast<unsigned>((lastHigh + 1u) % 24u),
                static_cast<unsigned>(peakUv / 10u),
                static_cast<unsigned>(peakUv % 10u));

  char payload[Controllers::NotificationManager::MessageSize];
  const size_t tLen = std::min<size_t>(std::strlen(titleBuf), 26u);
  std::memcpy(payload, titleBuf, tLen);
  payload[tLen] = '\0';
  const size_t maxBody = (Controllers::NotificationManager::MessageSize - 2u) - tLen;
  const size_t bLen = std::min<size_t>(std::strlen(bodyBuf), maxBody);
  std::memcpy(payload + tLen + 1u, bodyBuf, bLen);
  const auto totalSize = static_cast<uint8_t>(tLen + 1u + bLen + 1u);

  Controllers::NotificationManager::Notification notif(payload, totalSize);
  notif.category = Controllers::NotificationManager::Categories::SimpleAlert;
  notificationManager.Push(std::move(notif));

  if (settingsController.GetNotificationStatus() == Pinetime::Controllers::Settings::Notification::On &&
      !lucidSleepActive.load(std::memory_order_acquire)) {
    if (IsSleeping()) {
      GoToRunning();
    }
    displayApp.PushMessage(Pinetime::Applications::Display::Messages::NewNotification);
  }
}

uint8_t SystemTask::GetCurrentUvTenths() const {
#ifndef PINETIME_IS_RECOVERY
  using Pinetime::Applications::Screens::UvIndex;
  if (!uvCacheValid) {
    return 0u;
  }
  const uint32_t curDay = CurrentStepsEpochDay();
  if (curDay == 0u) {
    return 0u;
  }
  uint8_t dayBase = 0u;
  if (curDay == uvTodayEpochDay) {
    dayBase = 0u;
  } else if (curDay == uvTodayEpochDay + 1u) {
    dayBase = 24u;
  } else {
    return 0u;
  }
  const uint8_t curH = static_cast<uint8_t>(dateTimeController.Hours() % 24u);
  const uint8_t val = uvHourlyTenths[dayBase + curH];
  return (val == UvIndex::kUnavailableU8) ? 0u : val;
#else
  return 0u;
#endif
}

uint32_t SystemTask::CurrentStepsEpochDay() const {
  const uint16_t y = dateTimeController.Year();
  if (y < 2024) {
    return 0;
  }
  return Controllers::CalendarController::DaysFromCivil(y, static_cast<int32_t>(dateTimeController.Month()), dateTimeController.Day());
}

void SystemTask::LoadSteps() {
  const uint32_t todayDay = CurrentStepsEpochDay();
  lfs_file_t file;
  bool valid = false;
  StepsSaveData data {};
  if (fs.FileOpen(&file, kStepsSavePath, LFS_O_RDONLY) == LFS_ERR_OK) {
    const int n = fs.FileRead(&file, reinterpret_cast<uint8_t*>(&data), sizeof(data));
    fs.FileClose(&file);
    valid = (n == static_cast<int>(sizeof(data)) && data.magic == kStepsSaveMagic && data.checksum == StepsChecksum(data));
  }

  if (valid) {
    if (todayDay == 0 || data.epochDay == 0 || data.epochDay == todayDay) {
      motionController.RestoreSteps(data.today, data.yesterday);
      savedStepsEpochDay = (todayDay != 0) ? todayDay : data.epochDay;
      if (todayDay != 0 && data.epochDay == 0) {
        SaveSteps(true);
      }
    } else if (todayDay == data.epochDay + 1u) {
      motionController.RestoreSteps(0, data.today);
      savedStepsEpochDay = todayDay;
      SaveSteps(true);
    } else {
      motionController.RestoreSteps(0, 0);
      savedStepsEpochDay = todayDay;
      SaveSteps(true);
    }
  } else {
    savedStepsEpochDay = todayDay;
  }

  lastSavedToday = motionController.NbSteps(Controllers::MotionController::Days::Today);
  lastSavedYesterday = motionController.NbSteps(Controllers::MotionController::Days::Yesterday);
  lastStepsSaveTick = xTaskGetTickCount();
}

void SystemTask::SaveSteps(bool force) {
  const uint32_t today = motionController.NbSteps(Controllers::MotionController::Days::Today);
  const uint32_t yesterday = motionController.NbSteps(Controllers::MotionController::Days::Yesterday);
  if (!force && today == lastSavedToday && yesterday == lastSavedYesterday) {
    return;
  }

  const uint32_t day = (savedStepsEpochDay != 0) ? savedStepsEpochDay : CurrentStepsEpochDay();
  StepsSaveData data {kStepsSaveMagic, day, today, yesterday, 0};
  data.checksum = StepsChecksum(data);

  const bool needWakeSpi = (state == SystemTaskState::Sleeping && !fsFlashAwake.load(std::memory_order_relaxed));
  if (needWakeSpi) {
    spi.Wakeup();
    spiNorFlash.Wakeup();
  }

  lfs_file_t file;
  if (fs.FileOpen(&file, kStepsSavePath, LFS_O_RDWR | LFS_O_CREAT | LFS_O_TRUNC) == LFS_ERR_OK) {
    fs.FileWrite(&file, reinterpret_cast<const uint8_t*>(&data), sizeof(data));
    fs.FileClose(&file);
    savedStepsEpochDay = day;
    lastSavedToday = today;
    lastSavedYesterday = yesterday;
    lastStepsSaveTick = xTaskGetTickCount();
  }

  if (needWakeSpi) {
    if (BootloaderVersion::IsValid()) {
      spiNorFlash.Sleep();
    }
    spi.Sleep();
  }
}

void SystemTask::ReconcileStepsDate() {
  const uint32_t todayDay = CurrentStepsEpochDay();
  if (todayDay == 0) {
    return;
  }
  if (savedStepsEpochDay == 0) {
    savedStepsEpochDay = todayDay;
    SaveSteps(true);
    return;
  }
  if (todayDay == savedStepsEpochDay) {
    return;
  }
  motionSensor.ResetStepCounter();
  if (todayDay == savedStepsEpochDay + 1u) {
    motionController.AdvanceDay();
  } else {
    motionController.RestoreSteps(0, 0);
  }
  savedStepsEpochDay = todayDay;
  SaveSteps(true);
}
#endif

void SystemTask::PushMessage(System::Messages msg) {
  if (in_isr()) {
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    xQueueSendFromISR(systemTasksMsgQueue, &msg, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
  } else {
    xQueueSend(systemTasksMsgQueue, &msg, portMAX_DELAY);
  }
}
