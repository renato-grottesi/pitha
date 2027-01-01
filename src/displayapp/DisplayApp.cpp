#include "displayapp/DisplayApp.h"
#include <libraries/log/nrf_log.h>
#include "displayapp/screens/HeartRate.h"
//#include "displayapp/screens/Motion.h"
#include "displayapp/screens/Timer.h"
#include "displayapp/screens/Alarm.h"
#include "components/battery/BatteryController.h"
#include "components/ble/BleController.h"
#include "components/datetime/DateTimeController.h"
#include "components/ble/NotificationManager.h"
#include "components/motion/MotionController.h"
#include "components/motor/MotorController.h"
#include "displayapp/screens/ApplicationList.h"
#include "displayapp/screens/FirmwareUpdate.h"
#include "displayapp/screens/FirmwareValidation.h"
//#include "displayapp/screens/InfiniPaint.h"
#include "displayapp/screens/Paddle.h"
#include "displayapp/screens/StopWatch.h"
#include "displayapp/screens/Metronome.h"
#include "displayapp/screens/Notifications.h"
#include "displayapp/screens/EmergencyAlert.h"
#include "displayapp/screens/SystemInfo.h"
#include "displayapp/screens/Tile.h"
#include "displayapp/screens/Twos.h"
#include "displayapp/screens/FlashLight.h"
#include "displayapp/screens/BatteryInfo.h"
#include "displayapp/screens/Steps.h"
#include "displayapp/screens/Weather.h"
#include "displayapp/screens/PassKey.h"
#include "displayapp/screens/Error.h"
#include "displayapp/screens/Calculator.h"
#include "displayapp/screens/Pomodoro.h"
#include "displayapp/screens/CookingTimer.h"
#include "displayapp/screens/Breathe.h"
#include "displayapp/screens/Lucid.h"
#include "displayapp/screens/SolarCompass.h"

#include "drivers/Cst816s.h"
#include "drivers/St7789.h"
#include "drivers/Watchdog.h"
#include "systemtask/SystemTask.h"
#include "systemtask/Messages.h"

#include "displayapp/screens/settings/QuickSettings.h"
#include "displayapp/screens/settings/Settings.h"
#include "displayapp/screens/settings/SettingAutoAway.h"
#include "displayapp/screens/settings/SettingWatchFace.h"
#include "displayapp/screens/settings/SettingUnitsTime.h"
#include "displayapp/screens/settings/SettingDisplay.h"
#include "displayapp/screens/settings/SettingSetDateTime.h"
#include "displayapp/screens/settings/SettingAlerts.h"
#include "displayapp/screens/settings/SettingHealth.h"
#include "displayapp/screens/settings/SettingShakeThreshold.h"
#include "displayapp/screens/settings/SettingBluetooth.h"
#include "displayapp/screens/settings/SettingSystem.h"
#include "displayapp/screens/settings/SettingOTA.h"
#include "displayapp/screens/AtAGlance.h"

#include "utility/Math.h"

#include "libs/lv_conf.h"
#include "UserApps.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>

using namespace Pinetime::Applications;
using namespace Pinetime::Applications::Display;

namespace {
  inline bool in_isr() {
    return (SCB->ICSR & SCB_ICSR_VECTACTIVE_Msk) != 0;
  }

  void TimerCallback(TimerHandle_t xTimer) {
    auto* dispApp = static_cast<DisplayApp*>(pvTimerGetTimerID(xTimer));
    dispApp->PushMessage(Display::Messages::TimerDone);
  }

  void PomodoroTimerCallback(TimerHandle_t xTimer) {
    auto* dispApp = static_cast<DisplayApp*>(pvTimerGetTimerID(xTimer));
    dispApp->PushMessage(Display::Messages::PomodoroTimerDone);
  }

  void CookingTimerCallback(TimerHandle_t xTimer) {
    auto* dispApp = static_cast<DisplayApp*>(pvTimerGetTimerID(xTimer));
    dispApp->PushMessage(Display::Messages::CookingTimerDone);
  }

  void BreatheTimerCallback(TimerHandle_t xTimer) {
    auto* dispApp = static_cast<DisplayApp*>(pvTimerGetTimerID(xTimer));
    dispApp->PushMessage(Display::Messages::BreatheTimerDone);
  }

  void LucidTimerCallback(TimerHandle_t xTimer) {
    auto* dispApp = static_cast<DisplayApp*>(pvTimerGetTimerID(xTimer));
    dispApp->PushMessage(Display::Messages::LucidTimerDone);
  }
}

DisplayApp::DisplayApp(Drivers::St7789& lcd,
                       const Drivers::Cst816S& touchPanel,
                       const Controllers::Battery& batteryController,
                       const Controllers::Ble& bleController,
                       Controllers::DateTime& dateTimeController,
                       const Drivers::Watchdog& watchdog,
                       Pinetime::Controllers::NotificationManager& notificationManager,
                       Pinetime::Controllers::HeartRateController& heartRateController,
                       Controllers::Settings& settingsController,
                       Pinetime::Controllers::MotorController& motorController,
                       Pinetime::Controllers::MotionController& motionController,
                       Pinetime::Controllers::StopWatchController& stopWatchController,
                       Pinetime::Controllers::AlarmController& alarmController,
                       Pinetime::Controllers::BrightnessController& brightnessController,
                       Pinetime::Controllers::TouchHandler& touchHandler,
                       Pinetime::Controllers::FS& filesystem,
                       Pinetime::Drivers::SpiNorFlash& spiNorFlash)
  : lcd {lcd},
    touchPanel {touchPanel},
    batteryController {batteryController},
    bleController {bleController},
    dateTimeController {dateTimeController},
    watchdog {watchdog},
    notificationManager {notificationManager},
    heartRateController {heartRateController},
    settingsController {settingsController},
    motorController {motorController},
    motionController {motionController},
    stopWatchController {stopWatchController},
    alarmController {alarmController},
    brightnessController {brightnessController},
    touchHandler {touchHandler},
    filesystem {filesystem},
    spiNorFlash {spiNorFlash},
    lvgl {lcd, filesystem},
    timer(this, TimerCallback),
    pomodoroController(this, PomodoroTimerCallback),
    cookingTimerController(this, CookingTimerCallback),
    breatheController(this, BreatheTimerCallback, heartRateController, dateTimeController, filesystem),
    lucidController(this,
                    LucidTimerCallback,
                    heartRateController,
                    breatheController,
                    motionController,
                    dateTimeController,
                    settingsController,
                    filesystem),
    petController(filesystem),
    controllers {batteryController,
                 bleController,
                 dateTimeController,
                 notificationManager,
                 heartRateController,
                 settingsController,
                 motorController,
                 motionController,
                 stopWatchController,
                 alarmController,
                 brightnessController,
                 nullptr,
                 filesystem,
                 timer,
                 pomodoroController,
                 cookingTimerController,
                 breatheController,
                 &lucidController,
                 nullptr,
                 this,
                 lvgl,
                 nullptr,
                 nullptr,
                 petController} {
}

void DisplayApp::Start(System::BootErrors error) {
  msgQueue = xQueueCreate(queueSize, itemSize);

  bootError = error;

  if (pdPASS != xTaskCreate(DisplayApp::Process, "displayapp", 800, this, 0, &taskHandle)) {
    APP_ERROR_HANDLER(NRF_ERROR_NO_MEM);
  }
}

void DisplayApp::Process(void* instance) {
  auto* app = static_cast<DisplayApp*>(instance);
  NRF_LOG_INFO("displayapp task started!");
  app->Init();

  if (app->bootError == System::BootErrors::TouchController) {
    app->LoadNewScreen(Apps::Error, DisplayApp::FullRefreshDirections::None);
  } else {
    app->LoadNewScreen(Apps::Clock, DisplayApp::FullRefreshDirections::None);
  }

  while (true) {
    app->Refresh();
  }
}

void DisplayApp::Init() {
  lcd.Init();
  motorController.Init();
  motorController.SetUiHapticsEnabled(settingsController.GetUiHapticsEnabled());
  brightnessController.Init();
  ApplyBrightness();
  lvgl.Init();
  breatheController.Init();
  lucidController.Init();
  petController.Init(breatheController.GetStats().totalSessions,
                     lucidController.GetStats().totalNights,
                     motionController.NbSteps(),
                     dateTimeController.Day());
  lastLucidSleeping = lucidController.IsSleeping();
  if (systemTask != nullptr) {
    systemTask->SetLucidSleepActive(lastLucidSleeping);
  }
  if (lastLucidSleeping) {
    motorController.SetUiHapticsEnabled(false);
    ApplyBrightness();
  }
}

TickType_t DisplayApp::CalculateSleepTime() {
  // Calculates how many system ticks DisplayApp should sleep before rendering the next AOD frame
  // Next frame time is frame count * refresh period (ms) * tick rate

  // Avoid overflow when numerator would be > uint32 max
  // in this case around 18 hours (=overflow frame count / always on refresh period)
  constexpr TickType_t overflowFrameCount = std::numeric_limits<TickType_t>::max() / ((configTICK_RATE_HZ / 8) * alwaysOnRefreshPeriod);

  TickType_t ticksElapsed = xTaskGetTickCount() - alwaysOnStartTime;
  // Divide both the numerator and denominator by 8 (=GCD(1000,1024))
  // to increase the number of ticks (frames) before the overflow tick is reached
  TickType_t targetRenderTick =
    Utility::RoundedDiv((configTICK_RATE_HZ / 8) * alwaysOnFrameCount * alwaysOnRefreshPeriod, static_cast<uint32_t>(1000 / 8));
  // Assumptions

  // Tick rate is multiple of 8
  // Needed for division trick above
  static_assert(configTICK_RATE_HZ % 8 == 0);

  // Frame count must always wraparound more often than the system tick count does
  // Always on overflow time (ms) < system tick overflow time (ms)
  // Using 64bit ints here to avoid overflow
  static_assert((uint64_t) overflowFrameCount * (uint64_t) alwaysOnRefreshPeriod <
                (uint64_t) std::numeric_limits<TickType_t>::max() * 1000ULL / configTICK_RATE_HZ);

  if (alwaysOnFrameCount == overflowFrameCount) {
    alwaysOnFrameCount = 0;
    alwaysOnStartTime = xTaskGetTickCount();
  }
  if (targetRenderTick > ticksElapsed) {
    return targetRenderTick - ticksElapsed;
  } else {
    return 0;
  }
}

void DisplayApp::Refresh() {
  auto LoadPreviousScreen = [this]() {
    FullRefreshDirections returnDirection;
    switch (appStackDirections.Pop()) {
      case FullRefreshDirections::Up:
        returnDirection = FullRefreshDirections::Down;
        break;
      case FullRefreshDirections::Down:
        returnDirection = FullRefreshDirections::Up;
        break;
      case FullRefreshDirections::LeftAnim:
        returnDirection = FullRefreshDirections::RightAnim;
        break;
      case FullRefreshDirections::RightAnim:
        returnDirection = FullRefreshDirections::LeftAnim;
        break;
      default:
        returnDirection = FullRefreshDirections::None;
        break;
    }
    LoadScreen(returnAppStack.Pop(), returnDirection);
  };

  auto IsPastDimTime = [this]() -> bool {
    return lv_disp_get_inactive_time(nullptr) >= pdMS_TO_TICKS(settingsController.GetScreenTimeOut() - 2000);
  };

  auto IsPastSleepTime = [this]() -> bool {
    return lv_disp_get_inactive_time(nullptr) >= pdMS_TO_TICKS(settingsController.GetScreenTimeOut());
  };

  TickType_t queueTimeout;
  switch (state) {
    case States::Idle:
      queueTimeout = portMAX_DELAY;
      break;
    case States::AOD:
      if (canReturnToClockOnWake && (xTaskGetTickCount() - sleepEntryTick) >= pdMS_TO_TICKS(60000)) {
        canReturnToClockOnWake = false;
        LoadScreen(Apps::Clock, DisplayApp::FullRefreshDirections::None);
        appStackDirections.Reset();
        returnAppStack.Reset();
        if (currentScreen) {
          currentScreen->OnDisplaySleep();
        }
      } else if (!currentScreen->IsRunning()) {
        LoadPreviousScreen();
      }
      // Check we've slept long enough
      // Might not be true if the loop received an event
      // If not true, then wait that amount of time
      queueTimeout = CalculateSleepTime();
      if (queueTimeout == 0) {
        // Only advance the tick count when LVGL is done
        // Otherwise keep running the task handler while it still has things to draw
        // Note: under high graphics load, LVGL will always have more work to do
        if (lv_task_handler() > 0) {
          // Drop frames that we've missed if drawing/event handling took way longer than expected
          while (queueTimeout == 0) {
            alwaysOnFrameCount += 1;
            queueTimeout = CalculateSleepTime();
          }
        }
      }
      break;
    case States::Running:
      if (!currentScreen->IsRunning()) {
        LoadPreviousScreen();
      }
      queueTimeout = lv_task_handler();

      if (currentApp == Apps::Clock && touchHandler.IsTouching()) {
        const TickType_t now = xTaskGetTickCount();
        const uint16_t tx = touchHandler.GetX();
        const uint16_t ty = touchHandler.GetY();
        if (!watchFaceHoldActive) {
          watchFaceHoldActive = true;
          watchFaceHoldTriggered = false;
          watchFaceHoldStartTick = now;
          watchFaceHoldStartX = tx;
          watchFaceHoldStartY = ty;
        } else if (!watchFaceHoldTriggered) {
          const int32_t dx = static_cast<int32_t>(tx) - static_cast<int32_t>(watchFaceHoldStartX);
          const int32_t dy = static_cast<int32_t>(ty) - static_cast<int32_t>(watchFaceHoldStartY);
          if (dx > 24 || dx < -24 || dy > 24 || dy < -24) {
            watchFaceHoldTriggered = true;
          } else {
            lv_disp_trig_activity(nullptr);
            if (queueTimeout > pdMS_TO_TICKS(50)) {
              queueTimeout = pdMS_TO_TICKS(50);
            }
          }
        }
      } else {
        watchFaceHoldActive = false;
        watchFaceHoldTriggered = false;
      }

      if (lucidController.IsSleeping() != lastLucidSleeping) {
        lastLucidSleeping = lucidController.IsSleeping();
        if (systemTask != nullptr) {
          systemTask->SetLucidSleepActive(lastLucidSleeping);
        }
        if (!isDimmed) {
          ApplyBrightness();
        }
      }

      if (!systemTask->IsSleepDisabled() && IsPastDimTime()) {
        if (!isDimmed) {
          isDimmed = true;
          brightnessController.Set(Controllers::BrightnessController::Levels::Low);
        }
        if (IsPastSleepTime() && uxQueueMessagesWaiting(msgQueue) == 0) {
          PushMessageToSystemTask(System::Messages::GoToSleep);
          // Can't set state to Idle here, something may send
          // DisableSleeping before this GoToSleep arrives
          // Instead we check we have no messages queued before sending GoToSleep
          // This works as the SystemTask is higher priority than DisplayApp
          // As soon as we send GoToSleep, SystemTask pre-empts DisplayApp
          // Whenever DisplayApp is running again, it is guaranteed that
          // SystemTask has handled the message
          // If it responded, we will have a GoToSleep waiting in the queue
          // By checking that there are no messages in the queue, we avoid
          // resending GoToSleep when we already have a response
          // SystemTask is resilient to duplicate messages, this is an
          // optimisation to reduce pressure on the message queues
        }
      } else if (isDimmed) {
        isDimmed = false;
        ApplyBrightness();
      }
      break;
    default:
      queueTimeout = portMAX_DELAY;
      break;
  }

  if (pendingSecondPulse) {
    const TickType_t now = xTaskGetTickCount();
    const int32_t diff = static_cast<int32_t>(secondPulseTick - now);
    if (diff <= 0) {
      pendingSecondPulse = false;
      motorController.RunUiHaptic(secondPulseMs);
    } else if (queueTimeout == portMAX_DELAY || static_cast<TickType_t>(diff) < queueTimeout) {
      queueTimeout = static_cast<TickType_t>(diff);
    }
  }

  Messages msg;
  if (xQueueReceive(msgQueue, &msg, queueTimeout) == pdTRUE) {
    switch (msg) {
      case Messages::GoToSleep:
      case Messages::GoToAOD:
        // Checking if SystemTask is sleeping is purely an optimisation.
        // If it's no longer sleeping since it sent GoToSleep, it has
        // cancelled the sleep and transitioned directly from
        // GoingToSleep->Running, so we are about to receive GoToRunning
        // and can ignore this message. If it wasn't ignored, DisplayApp
        // would go to sleep and then immediately re-wake
        if (state != States::Running || !systemTask->IsSleeping()) {
          break;
        }
        while (brightnessController.Level() != Controllers::BrightnessController::Levels::Low) {
          brightnessController.Lower();
          vTaskDelay(100);
        }
        // Turn brightness down (or set to AlwaysOn mode)
        if (msg == Messages::GoToAOD) {
          brightnessController.Set(Controllers::BrightnessController::Levels::AlwaysOn);
        } else {
          brightnessController.Set(Controllers::BrightnessController::Levels::Off);
        }
        // Since the active screen is not really an app, go back to Clock.
        if (currentApp == Apps::Launcher || currentApp == Apps::TimeMenu || currentApp == Apps::GamesMenu ||
            currentApp == Apps::ExerciseMenu || currentApp == Apps::UtilitiesMenu || currentApp == Apps::HomeAssistantMenu ||
            currentApp == Apps::OfficeMenu || currentApp == Apps::Notifications || currentApp == Apps::NotificationsPreview ||
            currentApp == Apps::QuickSettings || currentApp == Apps::AtAGlance || currentApp == Apps::Settings) {
          LoadScreen(Apps::Clock, DisplayApp::FullRefreshDirections::None);
          appStackDirections.Reset();
          returnAppStack.Reset();
          // Wait for the clock app to load before moving on (bounded to prevent deadlock on animated watchfaces).
          for (int i = 0; i < 4 && !lv_task_handler(); ++i) {
          }
        }
        if (currentScreen) {
          currentScreen->OnDisplaySleep();
          lv_refr_now(nullptr);
        }
        // Clear any ongoing touch pressed events
        // Without this LVGL gets stuck in the pressed state and will keep refreshing the
        // display activity timer causing the screen to never sleep after timeout
        lvgl.ClearTouchState();
        sleepEntryTick = xTaskGetTickCount();
        canReturnToClockOnWake =
          (currentApp != Apps::Clock && currentApp != Apps::FirmwareUpdate && currentApp != Apps::Error && currentApp != Apps::PassKey &&
           !(currentApp == Apps::Breathe && (breatheController.IsRunning() || breatheController.HasSummary())) &&
           !(currentApp == Apps::Lucid && lucidController.HasActivePrompt()));
        if (msg == Messages::GoToAOD) {
          lcd.LowPowerOn();
          // Record idle entry time
          alwaysOnFrameCount = 0;
          alwaysOnStartTime = xTaskGetTickCount();
          PushMessageToSystemTask(Pinetime::System::Messages::OnDisplayTaskAOD);
          state = States::AOD;
        } else {
          lcd.Sleep();
          PushMessageToSystemTask(Pinetime::System::Messages::OnDisplayTaskSleeping);
          state = States::Idle;
        }
        break;
      case Messages::NotifyDeviceActivity:
        lv_disp_trig_activity(nullptr);
        break;
      case Messages::GoToRunning:
        // If SystemTask is sleeping, the GoToRunning message is old
        // and must be ignored. Otherwise DisplayApp will use SPI
        // that is powered down and cause bad behaviour
        if (state == States::Running || systemTask->IsSleeping()) {
          break;
        }
        if (state == States::AOD) {
          lcd.LowPowerOff();
        } else {
          lcd.Wakeup();
        }
        breatheController.FlushPendingSave();
        lucidController.FlushPendingSave();
        petController.FlushPendingSave();
        Screens::SolarCompass::FlushHaSync(controllers.haService, filesystem);
        if (canReturnToClockOnWake && (xTaskGetTickCount() - sleepEntryTick) >= pdMS_TO_TICKS(60000)) {
          LoadScreen(Apps::Clock, DisplayApp::FullRefreshDirections::None);
          appStackDirections.Reset();
          returnAppStack.Reset();
          for (int i = 0; i < 4 && !lv_task_handler(); ++i) {
          }
          lv_refr_now(nullptr);
        }
        canReturnToClockOnWake = false;
        lv_disp_trig_activity(nullptr);
        if (currentScreen) {
          currentScreen->OnDisplayWake();
        }
        ApplyBrightness();
        state = States::Running;
        UpdatePetHooks(true);
        break;
      case Messages::UpdateBleConnection:
        // Only used for recovery firmware
        break;
      case Messages::NewNotification:
        canReturnToClockOnWake = false;
        if (notificationManager.GetLastNotification().category ==
            Controllers::NotificationManager::Categories::HighProriotyAlert) {
          isDimmed = false;
          brightnessController.Set(Controllers::BrightnessController::Levels::High);
          lv_disp_trig_activity(nullptr);
          if (currentApp == Apps::EmergencyAlert && currentScreen != nullptr) {
            static_cast<Screens::EmergencyAlert*>(currentScreen.get())->OnNewEmergencyNotification();
          } else {
            LoadNewScreen(Apps::EmergencyAlert, DisplayApp::FullRefreshDirections::Down);
          }
        } else if (currentApp != Apps::EmergencyAlert) {
          LoadNewScreen(Apps::NotificationsPreview, DisplayApp::FullRefreshDirections::Down);
        }
        break;
      case Messages::TimerDone: {
        canReturnToClockOnWake = false;
        if (state != States::Running) {
          PushMessageToSystemTask(System::Messages::GoToRunning);
        }
        lv_disp_trig_activity(nullptr);
        // Load timer app if not loaded
        if (currentApp != Apps::Timer) {
          LoadNewScreen(Apps::Timer, DisplayApp::FullRefreshDirections::Up);
        } else {
          // Set the timer to ringing mode if already loaded
          auto* timerScreen = static_cast<Screens::Timer*>(currentScreen.get());
          timerScreen->SetTimerRinging();
        }
        break;
      }
      case Messages::PomodoroTimerDone: {
        canReturnToClockOnWake = false;
        const bool wasWork = (pomodoroController.GetPhase() == Controllers::PomodoroController::Phase::Work);
        pomodoroController.OnTimerDone();
        if (wasWork) {
          const bool canAccessFlash = (state == States::Running && systemTask != nullptr && !systemTask->IsSleeping());
          petController.OnPomodoroWorkDone(canAccessFlash);
        }
        if (state != States::Running) {
          PushMessageToSystemTask(System::Messages::GoToRunning);
        }
        lv_disp_trig_activity(nullptr);
        if (currentApp != Apps::Pomodoro) {
          LoadNewScreen(Apps::Pomodoro, DisplayApp::FullRefreshDirections::Up);
        } else {
          auto* pomodoroScreen = static_cast<Screens::Pomodoro*>(currentScreen.get());
          pomodoroScreen->OnPhaseAlert();
        }
        break;
      }
      case Messages::CookingTimerDone: {
        if (cookingTimerController.OnTimerDone()) {
          const bool canAccessFlash = (state == States::Running && systemTask != nullptr && !systemTask->IsSleeping());
          petController.OnCookingTimerDone(canAccessFlash);
          canReturnToClockOnWake = false;
          if (state != States::Running) {
            PushMessageToSystemTask(System::Messages::GoToRunning);
          }
          lv_disp_trig_activity(nullptr);
          if (currentApp != Apps::CookingTimer) {
            LoadNewScreen(Apps::CookingTimer, DisplayApp::FullRefreshDirections::Up);
          } else {
            auto* cookingScreen = static_cast<Screens::CookingTimer*>(currentScreen.get());
            cookingScreen->OnPlateAlert();
          }
        }
        break;
      }
      case Messages::BreatheTimerDone: {
        const bool canAccessFlash = (state == States::Running && systemTask != nullptr && !systemTask->IsSleeping());
        breatheController.OnTimerDone(motorController, canAccessFlash);
        break;
      }
      case Messages::StartSleepMeditation: {
        if (!lucidController.IsSleeping()) {
          break;
        }
        const bool canAccessFlash = (state == States::Running && systemTask != nullptr && !systemTask->IsSleeping());
        lucidController.CancelActiveHrBurst();
        breatheController.Start(Controllers::BreatheController::Mode::Extended,
                                Controllers::BreatheController::DurationMinutes[0],
                                motorController,
                                canAccessFlash);
        break;
      }
      case Messages::LucidCueAck:
        lucidController.OnCueAck(motorController);
        break;
      case Messages::LucidTimerDone: {
        const bool canAccessFlash = (state == States::Running && systemTask != nullptr && !systemTask->IsSleeping());
        const auto prompt = lucidController.OnTimerDone(motorController, canAccessFlash);
        if (prompt == Controllers::LucidController::Prompt::RealityCheck || prompt == Controllers::LucidController::Prompt::AwakeCheck) {
          canReturnToClockOnWake = false;
          if (state != States::Running) {
            PushMessageToSystemTask(System::Messages::GoToRunning);
          }
          lv_disp_trig_activity(nullptr);
          if (currentApp != Apps::Lucid) {
            LoadNewScreen(Apps::Lucid, DisplayApp::FullRefreshDirections::Up);
          } else {
            static_cast<Screens::Lucid*>(currentScreen.get())->SyncFromPrompt();
          }
        }
        break;
      }
      case Messages::AlarmTriggered:
        canReturnToClockOnWake = false;
        if (currentApp == Apps::Alarm) {
          auto* alarm = static_cast<Screens::Alarm*>(currentScreen.get());
          alarm->SetAlerting();
        } else {
          LoadNewScreen(Apps::Alarm, DisplayApp::FullRefreshDirections::None);
        }
        break;
      case Messages::ShowPairingKey:
        canReturnToClockOnWake = false;
        LoadNewScreen(Apps::PassKey, DisplayApp::FullRefreshDirections::Up);
        motorController.RunForDuration(35);
        break;
      case Messages::TouchEvent: {
        if (state != States::Running) {
          break;
        }
        lvgl.SetNewTouchPoint(touchHandler.GetX(), touchHandler.GetY(), touchHandler.IsTouching());
        auto gesture = touchHandler.GestureGet();
        if (gesture == TouchEvents::None) {
          break;
        }
        auto LoadDirToReturnSwipe = [](DisplayApp::FullRefreshDirections refreshDirection) {
          switch (refreshDirection) {
            default:
            case DisplayApp::FullRefreshDirections::Up:
              return TouchEvents::SwipeDown;
            case DisplayApp::FullRefreshDirections::Down:
              return TouchEvents::SwipeUp;
            case DisplayApp::FullRefreshDirections::LeftAnim:
              return TouchEvents::SwipeRight;
            case DisplayApp::FullRefreshDirections::RightAnim:
              return TouchEvents::SwipeLeft;
          }
        };
        if (!currentScreen->OnTouchEvent(gesture)) {
          if (currentApp == Apps::Clock) {
            switch (gesture) {
              case TouchEvents::SwipeUp:
                PlayUiHaptic(10);
                LoadNewScreen(Apps::Launcher, DisplayApp::FullRefreshDirections::Up);
                break;
              case TouchEvents::SwipeDown:
                PlayUiHaptic(10);
                LoadNewScreen(Apps::Notifications, DisplayApp::FullRefreshDirections::Down);
                break;
              case TouchEvents::SwipeRight:
                PlayUiHaptic(10);
                LoadNewScreen(Apps::QuickSettings, DisplayApp::FullRefreshDirections::RightAnim);
                break;
              case TouchEvents::SwipeLeft:
                PlayUiHaptic(10);
                LoadNewScreen(Apps::AtAGlance, DisplayApp::FullRefreshDirections::LeftAnim);
                break;
              case TouchEvents::DoubleTap:
                PushMessageToSystemTask(System::Messages::GoToSleep);
                break;
              default:
                break;
            }
          } else if (gesture == LoadDirToReturnSwipe(appStackDirections.Top())) {
            LoadPreviousScreen();
          }
        } else {
          lvgl.CancelTap();
        }
      } break;
      case Messages::ButtonPushed:
        if (!currentScreen->OnButtonPushed()) {
          if (currentApp == Apps::Clock) {
            PushMessageToSystemTask(System::Messages::GoToSleep);
          } else {
            LoadPreviousScreen();
          }
        }
        break;
      case Messages::ButtonLongPressed:
        if (currentApp != Apps::Clock) {
          if (currentApp == Apps::Notifications) {
            LoadNewScreen(Apps::Clock, DisplayApp::FullRefreshDirections::Up);
          } else if (currentApp == Apps::QuickSettings) {
            LoadNewScreen(Apps::Clock, DisplayApp::FullRefreshDirections::LeftAnim);
          } else if (currentApp == Apps::AtAGlance) {
            LoadNewScreen(Apps::Clock, DisplayApp::FullRefreshDirections::RightAnim);
          } else {
            LoadNewScreen(Apps::Clock, DisplayApp::FullRefreshDirections::Down);
          }
          appStackDirections.Reset();
          returnAppStack.Reset();
        }
        break;
      case Messages::ButtonLongerPressed:
        // Create reboot app and open it instead
        LoadNewScreen(Apps::SysInfo, DisplayApp::FullRefreshDirections::Up);
        break;
      case Messages::ButtonDoubleClicked:
        if (lucidController.IsSleeping()) {
          PushMessage(Messages::StartSleepMeditation);
          PushMessageToSystemTask(System::Messages::GoToSleep);
        } else if (currentApp != Apps::HomeAssistantMenu) {
          LoadNewScreen(Apps::HomeAssistantMenu, DisplayApp::FullRefreshDirections::Up);
        }
        break;

      case Messages::BleFirmwareUpdateStarted:
        canReturnToClockOnWake = false;
        LoadNewScreen(Apps::FirmwareUpdate, DisplayApp::FullRefreshDirections::Down);
        break;
      case Messages::BleRadioEnableToggle:
        PushMessageToSystemTask(System::Messages::BleRadioEnableToggle);
        break;
      case Messages::Chime:
        motorController.RunForDuration(35);
        break;
      case Messages::PetHourlyTick:
        UpdatePetHooks(true);
        break;
    }
  }

  if (state == States::Running && touchHandler.IsTouching()) {
    if (currentApp == Apps::Clock) {
      if (!watchFaceHoldActive) {
        watchFaceHoldActive = true;
        watchFaceHoldTriggered = false;
        watchFaceHoldStartTick = xTaskGetTickCount();
        watchFaceHoldStartX = touchHandler.GetX();
        watchFaceHoldStartY = touchHandler.GetY();
      } else if (!watchFaceHoldTriggered) {
        const int32_t dx = static_cast<int32_t>(touchHandler.GetX()) - static_cast<int32_t>(watchFaceHoldStartX);
        const int32_t dy = static_cast<int32_t>(touchHandler.GetY()) - static_cast<int32_t>(watchFaceHoldStartY);
        if (dx > 24 || dx < -24 || dy > 24 || dy < -24) {
          watchFaceHoldTriggered = true;
        } else if ((xTaskGetTickCount() - watchFaceHoldStartTick) >= pdMS_TO_TICKS(2000)) {
          watchFaceHoldTriggered = true;
          watchFaceHoldActive = false;
          lvgl.CancelTap();
          motorController.RunUiHaptic(35);
          nextApp = Apps::SettingWatchFace;
          nextDirection = DisplayApp::FullRefreshDirections::Up;
        }
      }
    }
    if (nextApp == Apps::None) {
      currentScreen->OnTouchEvent(touchHandler.GetX(), touchHandler.GetY());
    }
  } else {
    watchFaceHoldActive = false;
    watchFaceHoldTriggered = false;
  }

  if (nextApp != Apps::None) {
    LoadNewScreen(nextApp, nextDirection);
    nextApp = Apps::None;
  }

  // Watch-wide milestone haptics (muted automatically when UI Haptics setting is Off)
  const bool powerNow = batteryController.IsPowerPresent();
  if (!powerStateInit) {
    powerStateInit = true;
    wasPowerPresent = powerNow;
  } else if (powerNow != wasPowerPresent) {
    if (powerNow) {
      PlayUiDoubleHaptic(20, 90, 32);
    }
    wasPowerPresent = powerNow;
  }

  const uint8_t batteryPct = batteryController.PercentRemaining();
  if (powerNow || batteryPct >= 20) {
    lowBatteryAlerted = false;
  } else if (batteryPct > 0 && batteryPct < 15 && !lowBatteryAlerted) {
    lowBatteryAlerted = true;
    motorController.RunUiHaptic(40);
  }

  const uint8_t today = dateTimeController.Day();
  const uint32_t steps = motionController.NbSteps();
  const uint32_t goal = settingsController.GetStepsGoal();
  if (!stepStateInit) {
    stepStateInit = true;
    lastStepDay = today;
    stepGoalReachedToday = (goal > 0 && steps >= goal);
  } else {
    if (today != lastStepDay || (goal > 0 && steps < goal)) {
      lastStepDay = today;
      stepGoalReachedToday = false;
    }
    if (goal > 0 && steps >= goal && !stepGoalReachedToday) {
      stepGoalReachedToday = true;
      PlayUiDoubleHaptic(22, 100, 36);
    }
  }

  UpdatePetHooks(false);
}

void DisplayApp::UpdatePetHooks(bool forceSim) {
  const TickType_t now = xTaskGetTickCount();
  const bool canAccessFlash = (state == States::Running && systemTask != nullptr && !systemTask->IsSleeping());

  const bool inGame = (state == States::Running) &&
                      (currentApp == Apps::Paddle || currentApp == Apps::Twos || currentApp == Apps::Breakout ||
                       currentApp == Apps::Yahtzee || currentApp == Apps::PacRing || currentApp == Apps::Dino ||
                       currentApp == Apps::Tabletop);
  if (inGame) {
    if (!gameActiveSession) {
      gameActiveSession = true;
      gameFirstSliceAwarded = false;
      gameSliceStartTick = now;
    } else {
      const TickType_t sliceTicks = gameFirstSliceAwarded ? pdMS_TO_TICKS(30000) : pdMS_TO_TICKS(15000);
      if ((now - gameSliceStartTick) >= sliceTicks) {
        petController.OnGamePlaySlice(!gameFirstSliceAwarded, canAccessFlash);
        gameFirstSliceAwarded = true;
        gameSliceStartTick = now;
      }
    }
  } else {
    gameActiveSession = false;
  }

  if (!forceSim && (now - lastPetPollTick) < pdMS_TO_TICKS(1000)) {
    return;
  }
  lastPetPollTick = now;

  const auto& breatheSum = breatheController.GetSummary();
  const auto hrState = heartRateController.State();
  const bool hrRunning =
    (hrState != Controllers::HeartRateController::States::Stopped && hrState != Controllers::HeartRateController::States::NotEnoughData);
  petController.PollSensorsAndSessions(breatheController.GetStats().totalSessions,
                                       breatheSum.elapsedSeconds,
                                       breatheSum.calmScore,
                                       lucidController.GetStats().totalNights,
                                       lucidController.GetStats().lastSleepMinutes,
                                       motionController.NbSteps(),
                                       dateTimeController.Day(),
                                       heartRateController.HeartRate(),
                                       hrRunning,
                                       now,
                                       canAccessFlash);

  const std::time_t nowSec = std::chrono::system_clock::to_time_t(
    std::chrono::time_point_cast<std::chrono::system_clock::duration>(dateTimeController.CurrentDateTime()));
  const uint32_t nowUnix = (nowSec > 0) ? static_cast<uint32_t>(nowSec) : 0u;
  if (petController.UpdateSimulation(nowUnix, dateTimeController.Hours(), lucidController.IsSleeping(), canAccessFlash)) {
    char payload[Controllers::NotificationManager::MessageSize];
    char body[64];
    std::snprintf(body,
                  sizeof(body),
                  "%s needs care!\nFood %u%% Stress %u%%",
                  Controllers::PetController::SpeciesName(petController.GetSpecies()),
                  static_cast<unsigned>(petController.GetSave().food),
                  static_cast<unsigned>(petController.GetSave().stress));
    static constexpr const char kTitle[] = "Pet in danger!";
    constexpr size_t tLen = sizeof(kTitle) - 1u;
    std::memcpy(payload, kTitle, tLen + 1u);
    const size_t bLen = std::min<size_t>(std::strlen(body), sizeof(payload) - tLen - 2u);
    std::memcpy(payload + tLen + 1u, body, bLen);
    payload[tLen + 1u + bLen] = '\0';

    Controllers::NotificationManager::Notification notif(payload, static_cast<uint8_t>(tLen + 1u + bLen + 1u));
    notif.category = Controllers::NotificationManager::Categories::SimpleAlert;
    notificationManager.Push(std::move(notif));

    if (settingsController.GetNotificationStatus() == Controllers::Settings::Notification::On && !lucidController.IsSleeping()) {
      if (state != States::Running) {
        PushMessageToSystemTask(System::Messages::GoToRunning);
      }
      PushMessage(Messages::NewNotification);
    }
  }
}

void DisplayApp::StartApp(Apps app, DisplayApp::FullRefreshDirections direction) {
  nextApp = app;
  nextDirection = direction;
}

void DisplayApp::PlayUiHaptic(uint8_t ms) {
  motorController.RunUiHaptic(ms);
}

void DisplayApp::PlayUiDoubleHaptic(uint8_t firstMs, uint8_t gapMs, uint8_t secondMs) {
  if (!motorController.IsUiHapticsEnabled()) {
    return;
  }
  motorController.RunUiHaptic(firstMs);
  pendingSecondPulse = true;
  secondPulseMs = secondMs;
  secondPulseTick = xTaskGetTickCount() + pdMS_TO_TICKS(gapMs);
}

void DisplayApp::LoadNewScreen(Apps app, DisplayApp::FullRefreshDirections direction) {
  // Don't add the same screen to the stack back to back.
  // This is mainly to fix an issue with receiving two notifications at the same time
  // and shouldn't happen otherwise.
  if (app != currentApp) {
    returnAppStack.Push(currentApp);
    appStackDirections.Push(direction);
  }
  LoadScreen(app, direction);
}

void DisplayApp::LoadScreen(Apps app, DisplayApp::FullRefreshDirections direction) {
  lvgl.CancelTap();
  lv_disp_trig_activity(nullptr);
  motorController.StopRinging();
  if (currentApp == Apps::EmergencyAlert && app != Apps::EmergencyAlert) {
    ApplyBrightness();
  }

  currentScreen.reset(nullptr);
  SetFullRefresh(direction);

  switch (app) {
    case Apps::Launcher: {
      if constexpr (UserAppTypes::Count <= 6) {
        currentScreen.reset(CreateTileMenu(controllers, userApps.data(), userApps.size()));
      } else {
        std::array<Screens::Tile::Applications, UserAppTypes::Count> apps;
        std::ranges::transform(userApps, apps.begin(), [this](const auto& userApp) {
          return Screens::Tile::Applications {userApp.icon, userApp.app, userApp.isAvailable(controllers.filesystem)};
        });
        currentScreen = std::make_unique<Screens::ApplicationList<UserAppTypes::Count>>(this,
                                                                                        settingsController,
                                                                                        batteryController,
                                                                                        bleController,
                                                                                        alarmController,
                                                                                        dateTimeController,
                                                                                        filesystem,
                                                                                        std::move(apps));
      }
    } break;
    case Apps::Clock: {
      const auto* watchFace = std::ranges::find_if(userWatchFaces, [this](const WatchFaceDescription& watchfaceDescription) {
        return watchfaceDescription.watchFace == settingsController.GetWatchFace();
      });
      if (watchFace != userWatchFaces.end()) {
        currentScreen.reset(watchFace->create(controllers));
      } else {
        currentScreen.reset(userWatchFaces[0].create(controllers));
      }
      settingsController.SetAppMenu(0);
    } break;
    case Apps::Error:
      currentScreen = std::make_unique<Screens::Error>(bootError);
      break;

    case Apps::FirmwareValidation:
      currentScreen = std::make_unique<Screens::FirmwareValidation>(validator);
      break;
    case Apps::FirmwareUpdate:
      currentScreen = std::make_unique<Screens::FirmwareUpdate>(bleController);
      break;

    case Apps::PassKey:
      currentScreen = std::make_unique<Screens::PassKey>(bleController, systemTask->nimble());
      break;

    case Apps::Notifications:
      currentScreen = std::make_unique<Screens::Notifications>(this,
                                                               notificationManager,
                                                               systemTask->nimble().alertService(),
                                                               motorController,
                                                               *systemTask,
                                                               Screens::Notifications::Modes::Normal);
      break;
    case Apps::NotificationsPreview:
      currentScreen = std::make_unique<Screens::Notifications>(this,
                                                               notificationManager,
                                                               systemTask->nimble().alertService(),
                                                               motorController,
                                                               *systemTask,
                                                               Screens::Notifications::Modes::Preview);
      break;
    case Apps::EmergencyAlert:
      currentScreen = std::make_unique<Screens::EmergencyAlert>(
        notificationManager, motorController, brightnessController, controllers.haService, *systemTask);
      break;
    case Apps::QuickSettings:
      currentScreen = std::make_unique<Screens::QuickSettings>(this,
                                                               batteryController,
                                                               dateTimeController,
                                                               brightnessController,
                                                               motorController,
                                                               settingsController,
                                                               bleController,
                                                               alarmController);
      break;
    case Apps::Settings:
      currentScreen = std::make_unique<Screens::Settings>(
        this, settingsController, *controllers.haService, brightnessController, batteryController, validator);
      break;
    case Apps::SettingAutoAway:
      currentScreen = std::make_unique<Screens::SettingAutoAway>(*controllers.haService, motorController);
      break;
    case Apps::SettingWatchFace: {
      std::array<Screens::SettingWatchFace::Item, UserWatchFaceTypes::Count> items;
      std::ranges::transform(userWatchFaces, items.begin(), [this](const WatchFaceDescription& userWatchFace) {
        return Screens::SettingWatchFace::Item {userWatchFace.name,
                                                userWatchFace.watchFace,
                                                userWatchFace.isAvailable(controllers.filesystem)};
      });
      currentScreen = std::make_unique<Screens::SettingWatchFace>(this, std::move(items), settingsController, filesystem);
    } break;
    case Apps::SettingUnitsTime:
      currentScreen = std::make_unique<Screens::SettingUnitsTime>(this, settingsController, motorController);
      break;
    case Apps::SettingDisplay:
      currentScreen = std::make_unique<Screens::SettingDisplay>(this, settingsController, brightnessController, motorController);
      break;
    case Apps::SettingSetDateTime:
      currentScreen = std::make_unique<Screens::SettingSetDateTime>(this, dateTimeController, settingsController);
      break;
    case Apps::SettingAlerts:
      currentScreen = std::make_unique<Screens::SettingAlerts>(settingsController, motorController);
      break;
    case Apps::SettingHealth:
      currentScreen = std::make_unique<Screens::SettingHealth>(settingsController, heartRateController, motorController);
      break;
    case Apps::AtAGlance:
      currentScreen = std::make_unique<Screens::AtAGlance>(this,
                                                           dateTimeController,
                                                           batteryController,
                                                           bleController,
                                                           alarmController,
                                                           settingsController,
                                                           heartRateController,
                                                           motionController,
                                                           controllers.weatherController,
                                                           controllers.haService,
                                                           breatheController);
      break;
    case Apps::SettingShakeThreshold:
      currentScreen = std::make_unique<Screens::SettingShakeThreshold>(settingsController, motionController, *systemTask);
      break;
    case Apps::SettingBluetooth:
      currentScreen = std::make_unique<Screens::SettingBluetooth>(this, settingsController, *controllers.haService, motorController);
      break;
    case Apps::SettingSystem:
      currentScreen = std::make_unique<Screens::SettingSystem>(this, settingsController, batteryController, validator, motorController);
      break;
    case Apps::SettingOTA:
      currentScreen = std::make_unique<Screens::SettingOTA>(this, settingsController);
      break;
    case Apps::BatteryInfo:
      currentScreen = std::make_unique<Screens::BatteryInfo>(batteryController);
      break;
    case Apps::SysInfo:
      currentScreen = std::make_unique<Screens::SystemInfo>(this,
                                                            dateTimeController,
                                                            batteryController,
                                                            brightnessController,
                                                            bleController,
                                                            watchdog,
                                                            motionController,
                                                            touchPanel,
                                                            spiNorFlash);
      break;
    case Apps::FlashLight:
      currentScreen = std::make_unique<Screens::FlashLight>(*systemTask, brightnessController);
      break;
    default: {
      const auto* d = std::ranges::find_if(userApps, [app](const AppDescription& appDescription) {
        return appDescription.app == app;
      });
      if (d != userApps.end()) {
        currentScreen.reset(d->create(controllers));
        break;
      }
      const auto* td = std::ranges::find_if(timeApps, [app](const AppDescription& appDescription) {
        return appDescription.app == app;
      });
      if (td != timeApps.end()) {
        currentScreen.reset(td->create(controllers));
        break;
      }
      const auto* gd = std::ranges::find_if(gameApps, [app](const AppDescription& appDescription) {
        return appDescription.app == app;
      });
      if (gd != gameApps.end()) {
        currentScreen.reset(gd->create(controllers));
        break;
      }
      const auto* ed = std::ranges::find_if(exerciseApps, [app](const AppDescription& appDescription) {
        return appDescription.app == app;
      });
      if (ed != exerciseApps.end()) {
        currentScreen.reset(ed->create(controllers));
        break;
      }
      const auto* ud = std::ranges::find_if(utilitiesApps, [app](const AppDescription& appDescription) {
        return appDescription.app == app;
      });
      if (ud != utilitiesApps.end()) {
        currentScreen.reset(ud->create(controllers));
        break;
      }
      const auto* hd = std::ranges::find_if(haApps, [app](const AppDescription& appDescription) {
        return appDescription.app == app;
      });
      if (hd != haApps.end()) {
        currentScreen.reset(hd->create(controllers));
        break;
      }
      const auto* od = std::ranges::find_if(officeApps, [app](const AppDescription& appDescription) {
        return appDescription.app == app;
      });
      if (od != officeApps.end()) {
        currentScreen.reset(od->create(controllers));
        break;
      }
      currentScreen.reset(userWatchFaces[0].create(controllers));
      break;
    }
  }
  currentApp = app;
}

void DisplayApp::PushMessage(Messages msg) {
  if (in_isr()) {
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    xQueueSendFromISR(msgQueue, &msg, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
  } else {
    TickType_t timeout = portMAX_DELAY;
    // Make xQueueSend() non-blocking if the message is a Notification message. We do this to avoid
    // deadlock between SystemTask and DisplayApp when their respective message queues are getting full
    // when a lot of notifications are received on a very short time span.
    if (msg == Messages::NewNotification || msg == Messages::PetHourlyTick || msg == Messages::LucidCueAck) {
      timeout = static_cast<TickType_t>(0);
    }

    xQueueSend(msgQueue, &msg, timeout);
  }
}

void DisplayApp::SetFullRefresh(DisplayApp::FullRefreshDirections direction) {
  switch (direction) {
    case DisplayApp::FullRefreshDirections::Down:
      lvgl.SetFullRefresh(Components::LittleVgl::FullRefreshDirections::Down);
      break;
    case DisplayApp::FullRefreshDirections::Up:
      lvgl.SetFullRefresh(Components::LittleVgl::FullRefreshDirections::Up);
      break;
    case DisplayApp::FullRefreshDirections::Left:
      lvgl.SetFullRefresh(Components::LittleVgl::FullRefreshDirections::Left);
      break;
    case DisplayApp::FullRefreshDirections::Right:
      lvgl.SetFullRefresh(Components::LittleVgl::FullRefreshDirections::Right);
      break;
    case DisplayApp::FullRefreshDirections::LeftAnim:
      lvgl.SetFullRefresh(Components::LittleVgl::FullRefreshDirections::LeftAnim);
      break;
    case DisplayApp::FullRefreshDirections::RightAnim:
      lvgl.SetFullRefresh(Components::LittleVgl::FullRefreshDirections::RightAnim);
      break;
    default:
      break;
  }
}

void DisplayApp::PushMessageToSystemTask(Pinetime::System::Messages message) {
  if (systemTask != nullptr) {
    systemTask->PushMessage(message);
  }
}

void DisplayApp::Register(Pinetime::System::SystemTask* systemTask) {
  this->systemTask = systemTask;
  this->controllers.systemTask = systemTask;
}

void DisplayApp::Register(Pinetime::Controllers::SimpleWeatherService* weatherService) {
  this->controllers.weatherController = weatherService;
}

void DisplayApp::Register(Pinetime::Controllers::HomeAssistantService* haService) {
  this->controllers.haService = haService;
  if (this->controllers.haService != nullptr) {
    this->controllers.haService->SetSettings(&settingsController);
    this->controllers.haService->SetLucidCueAckCallback(
      [](void* ctx) { static_cast<DisplayApp*>(ctx)->PushMessage(Display::Messages::LucidCueAck); }, this);
  }
  lucidController.SetServices(&alarmController, haService);
}

void DisplayApp::Register(Pinetime::Controllers::CalendarController* calendarController) {
  this->controllers.calendarController = calendarController;
}

void DisplayApp::ApplyBrightness() {
  auto brightness = settingsController.GetBrightness();
  if (lucidController.IsSleeping()) {
    brightness = Controllers::BrightnessController::Levels::Low;
  } else if (brightness != Controllers::BrightnessController::Levels::Low &&
             brightness != Controllers::BrightnessController::Levels::Medium &&
             brightness != Controllers::BrightnessController::Levels::High) {
    brightness = Controllers::BrightnessController::Levels::High;
  }
  brightnessController.Set(brightness);
}
