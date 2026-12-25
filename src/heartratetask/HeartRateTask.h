#pragma once
#include <FreeRTOS.h>
#include <cstdint>
#include <optional>
#include <task.h>
#include <queue.h>
#include <components/heartrate/Ppg.h>
#include "components/settings/Settings.h"

namespace Pinetime {
  namespace Drivers {
    class Hrs3300;
  }

  namespace Controllers {
    class HeartRateController;
    class MotionController;
  }

  namespace Applications {
    class HeartRateTask {
    public:
#ifdef PINETIME_ENABLE_HR_CAL
      enum class Messages : uint8_t { GoToSleep, WakeUp, Enable, Disable, SleepHoldReleased, RefreshInterval, StartCalibration, StopCalibration };
#else
      enum class Messages : uint8_t { GoToSleep, WakeUp, Enable, Disable, SleepHoldReleased, RefreshInterval };
#endif

      explicit HeartRateTask(Drivers::Hrs3300& heartRateSensor,
                             Controllers::HeartRateController& controller,
                             Controllers::Settings& settings,
                             Controllers::MotionController& motionController);
      void Start();
      void Work();
      void PushMessage(Messages msg);

    private:
#ifdef PINETIME_ENABLE_HR_CAL
      enum class States : uint8_t { Disabled, Waiting, BackgroundMeasuring, ForegroundMeasuring, Calibrating };
#else
      enum class States : uint8_t { Disabled, Waiting, BackgroundMeasuring, ForegroundMeasuring };
#endif
      static void Process(void* instance);
      bool HandleSensorData();
      void FinishBackgroundBurst();
      void StartMeasurement();
      void StopMeasurement();
#ifdef PINETIME_ENABLE_HR_CAL
      void HandleCalibrationData();
      void StartCalibrationMeasurement();
      void StopCalibrationMeasurement();
#endif
      void UpdateAgc(uint16_t hrs, uint16_t als);

      [[nodiscard]] bool BackgroundMeasurementNeeded() const;
      [[nodiscard]] std::optional<TickType_t> BackgroundMeasurementInterval() const;
      TickType_t CurrentTaskDelay();

      TaskHandle_t taskHandle;
      QueueHandle_t messageQueue;
      bool valueCurrentlyShown;
      bool measurementSucceeded;
      bool screenAsleep = false;
      bool foregroundEnabled = false;
      uint8_t bgOffWristCount = 0;
      States state = States::Disabled;
      uint16_t count;
#ifdef PINETIME_ENABLE_HR_CAL
      States stateBeforeCalibration = States::Disabled;
      uint16_t activeSamplePeriodMs = Controllers::Ppg::deltaTms;
      uint8_t activePresetId = 0;
      uint8_t lastCalStockBpm = 0;
#endif
      uint8_t agcLevel = 2;
      uint8_t agcHighCount = 0;
      uint8_t agcLowCount = 0;
      uint8_t agcCooldownSamples = 0;
      uint32_t burstSum = 0;
      uint16_t burstCount = 0;
      Drivers::Hrs3300& heartRateSensor;
      Controllers::HeartRateController& controller;
      Controllers::Settings& settings;
      Controllers::MotionController& motionController;
      Controllers::Ppg ppg;
      TickType_t lastMeasurementTime;
      TickType_t measurementStartTime;
#ifdef PINETIME_ENABLE_HR_CAL
      TickType_t calStartTick = 0;
#endif
    };

  }
}
