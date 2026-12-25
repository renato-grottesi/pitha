#include "heartratetask/HeartRateTask.h"
#include <drivers/Hrs3300.h>
#include <components/heartrate/HeartRateController.h>
#include <components/motion/MotionController.h>
#include <limits>

#include "utility/Math.h"

using namespace Pinetime::Applications;

namespace {
  constexpr TickType_t backgroundMeasurementTimeLimit = 25 * configTICK_RATE_HZ;
  constexpr uint16_t kBackgroundTargetSamples = 3;
  constexpr uint8_t kBackgroundMaxOffWristTriggers = 2;
}

std::optional<TickType_t> HeartRateTask::BackgroundMeasurementInterval() const {
  auto interval = settings.GetHeartRateBackgroundMeasurementInterval();
  if (!interval.has_value()) {
    return std::nullopt;
  }
  return interval.value() * configTICK_RATE_HZ;
}

bool HeartRateTask::BackgroundMeasurementNeeded() const {
  auto backgroundPeriod = BackgroundMeasurementInterval();
  if (!backgroundPeriod.has_value()) {
    return false;
  }
  return xTaskGetTickCount() - lastMeasurementTime >= backgroundPeriod.value();
};

TickType_t HeartRateTask::CurrentTaskDelay() {
  auto backgroundPeriod = BackgroundMeasurementInterval();
  TickType_t currentTime = xTaskGetTickCount();
  auto CalculateSleepTicks = [&]() {
    TickType_t elapsed = currentTime - measurementStartTime;

    // Target system tick is the elapsed sensor ticks multiplied by the sensor tick duration (i.e. the elapsed time)
    // multiplied by the system tick rate
    // Since the sensor tick duration is a whole number of milliseconds, we compute in milliseconds and then divide by 1000
    // To avoid the number of milliseconds overflowing a u32, we take a factor of 2 out of the divisor and dividend
    // (1024 / 2) * 65536 * 100 = 3355443200 which is less than 2^32

    // Guard against future tick rate changes
    static_assert((configTICK_RATE_HZ / 2ULL) * (std::numeric_limits<decltype(count)>::max() + 1ULL) *
                      static_cast<uint64_t>((Pinetime::Controllers::Ppg::deltaTms)) <
                    std::numeric_limits<uint32_t>::max(),
                  "Overflow");
#ifdef PINETIME_ENABLE_HR_CAL
    const uint32_t sampleIndex = (state == States::Calibrating) ? static_cast<uint32_t>(count) : (static_cast<uint32_t>(count) + 1U);
    const uint32_t periodMs = (state == States::Calibrating) ? static_cast<uint32_t>(activeSamplePeriodMs)
                                                             : static_cast<uint32_t>(Pinetime::Controllers::Ppg::deltaTms);
#else
    const uint32_t sampleIndex = static_cast<uint32_t>(count) + 1U;
    const uint32_t periodMs = static_cast<uint32_t>(Pinetime::Controllers::Ppg::deltaTms);
#endif
    TickType_t elapsedTarget =
      Utility::RoundedDiv(static_cast<uint32_t>(configTICK_RATE_HZ / 2) * sampleIndex * periodMs, static_cast<uint32_t>(1000 / 2));

    // On count overflow, reset both count and start time
    // Count is 16bit to avoid overflow in elapsedTarget
    // Count overflows every 100ms * u16 max = ~2 hours, much more often than the tick count (~48 days)
    // So no need to check for tick count overflow
    if (count == std::numeric_limits<decltype(count)>::max()) {
      count = 0;
      measurementStartTime = currentTime;
    }
    if (elapsedTarget > elapsed) {
      return elapsedTarget - elapsed;
    }
    return static_cast<TickType_t>(0);
  };
  switch (state) {
    case States::Disabled:
      return portMAX_DELAY;
    case States::Waiting:
      // Sleep until a new event if background measuring disabled
      if (!backgroundPeriod.has_value()) {
        return portMAX_DELAY;
      }
      // Sleep until the next background measurement
      if (currentTime - lastMeasurementTime < backgroundPeriod.value()) {
        return backgroundPeriod.value() - (currentTime - lastMeasurementTime);
      }
      // If one is due now, go straight away
      return 0;
    case States::BackgroundMeasuring:
    case States::ForegroundMeasuring:
#ifdef PINETIME_ENABLE_HR_CAL
    case States::Calibrating:
#endif
      return CalculateSleepTicks();
  }
  // Needed to keep dumb compiler happy, this is unreachable
  // Any new additions to States will cause the above switch statement not to compile, so this is safe
  return portMAX_DELAY;
}

HeartRateTask::HeartRateTask(Drivers::Hrs3300& heartRateSensor,
                             Controllers::HeartRateController& controller,
                             Controllers::Settings& settings,
                             Controllers::MotionController& motionController)
  : heartRateSensor {heartRateSensor}, controller {controller}, settings {settings}, motionController {motionController} {
}

void HeartRateTask::Start() {
  messageQueue = xQueueCreate(10, 1);
  controller.SetHeartRateTask(this);

  if (pdPASS != xTaskCreate(HeartRateTask::Process, "Heartrate", 640, this, 1, &taskHandle)) {
    APP_ERROR_HANDLER(NRF_ERROR_NO_MEM);
  }
}

void HeartRateTask::Process(void* instance) {
  auto* app = static_cast<HeartRateTask*>(instance);
  app->Work();
}

void HeartRateTask::Work() {
  // measurementStartTime is always initialised before use by StartMeasurement
  // Need to initialise lastMeasurementTime so that the first background measurement happens at a reasonable time
  lastMeasurementTime = xTaskGetTickCount();
  valueCurrentlyShown = false;
  if (BackgroundMeasurementInterval().has_value()) {
    state = States::Waiting;
  }

  while (true) {
    TickType_t delay = CurrentTaskDelay();
    Messages msg;
    States newState = state;

    if (xQueueReceive(messageQueue, &msg, delay) == pdTRUE) {
      switch (msg) {
        case Messages::GoToSleep:
          screenAsleep = true;
#ifdef PINETIME_ENABLE_HR_CAL
          if (state == States::Calibrating) {
            break;
          }
#endif
          if (foregroundEnabled && controller.KeepRunningWhileSleeping()) {
            break;
          }
          // Leaving HeartRate app and letting the screen sleep ends casual foreground tracking
          foregroundEnabled = false;
          if (state == States::Disabled) {
            break;
          }
          if (BackgroundMeasurementInterval().has_value()) {
            newState = BackgroundMeasurementNeeded() ? States::BackgroundMeasuring : States::Waiting;
          } else {
            newState = States::Disabled;
          }
          break;
        case Messages::WakeUp:
          screenAsleep = false;
#ifdef PINETIME_ENABLE_HR_CAL
          if (state == States::Calibrating) {
            break;
          }
#endif
          // Only run foreground HR on screen wake if explicitly enabled (never just because BG timer is Waiting)
          if (foregroundEnabled) {
            newState = States::ForegroundMeasuring;
          }
          break;
        case Messages::SleepHoldReleased:
          if (screenAsleep && !controller.KeepRunningWhileSleeping() && state == States::ForegroundMeasuring) {
            foregroundEnabled = false;
            if (BackgroundMeasurementInterval().has_value()) {
              newState = BackgroundMeasurementNeeded() ? States::BackgroundMeasuring : States::Waiting;
            } else {
              newState = States::Disabled;
            }
          }
          break;
        case Messages::RefreshInterval: {
          if (foregroundEnabled && (!screenAsleep || controller.KeepRunningWhileSleeping())) {
            break;
          }
          const auto period = BackgroundMeasurementInterval();
          if (period.has_value()) {
            if (period.value() == 0) {
              newState = States::BackgroundMeasuring;
            } else if (state == States::Disabled && controller.LastBurstAvg() == 0) {
              newState = States::Waiting;
              lastMeasurementTime = xTaskGetTickCount() - period.value();
            } else {
              newState = States::Waiting;
              lastMeasurementTime = xTaskGetTickCount();
            }
          } else {
            newState = States::Disabled;
          }
          break;
        }
        case Messages::Enable:
          foregroundEnabled = true;
#ifdef PINETIME_ENABLE_HR_CAL
          if (state == States::Calibrating) {
            stateBeforeCalibration = States::ForegroundMeasuring;
            break;
          }
#endif
          newState = States::ForegroundMeasuring;
          valueCurrentlyShown = false;
          break;
        case Messages::Disable:
          foregroundEnabled = false;
#ifdef PINETIME_ENABLE_HR_CAL
          if (state == States::Calibrating) {
            stateBeforeCalibration = BackgroundMeasurementInterval().has_value() ? States::Waiting : States::Disabled;
            break;
          }
#endif
          if (BackgroundMeasurementInterval().has_value()) {
            lastMeasurementTime = xTaskGetTickCount();
            newState = BackgroundMeasurementNeeded() ? States::BackgroundMeasuring : States::Waiting;
          } else {
            newState = States::Disabled;
          }
          break;
#ifdef PINETIME_ENABLE_HR_CAL
        case Messages::StartCalibration:
          if (state != States::Calibrating) {
            stateBeforeCalibration = state;
          }
          newState = States::Calibrating;
          break;
        case Messages::StopCalibration:
          if (state == States::Calibrating) {
            newState = stateBeforeCalibration;
          }
          break;
#endif
      }
    }
    if (newState == States::Waiting && BackgroundMeasurementNeeded()) {
      newState = States::BackgroundMeasuring;
    } else if (newState == States::BackgroundMeasuring && !BackgroundMeasurementNeeded()) {
      newState = States::Waiting;
    }

    // Apply state transition (switch sensor on/off)
#ifdef PINETIME_ENABLE_HR_CAL
    if (newState == States::Calibrating && state != States::Calibrating) {
      if (state == States::ForegroundMeasuring || state == States::BackgroundMeasuring) {
        StopMeasurement();
      }
      StartCalibrationMeasurement();
    } else if (state == States::Calibrating && newState != States::Calibrating) {
      StopCalibrationMeasurement();
      if (newState == States::ForegroundMeasuring || newState == States::BackgroundMeasuring) {
        StartMeasurement();
      }
    } else
#endif
    if ((newState == States::ForegroundMeasuring || newState == States::BackgroundMeasuring) &&
        (state == States::Waiting || state == States::Disabled)) {
      StartMeasurement();
    } else if ((newState == States::Waiting || newState == States::Disabled) &&
               (state == States::ForegroundMeasuring || state == States::BackgroundMeasuring)) {
      StopMeasurement();
    }
    state = newState;

#ifdef PINETIME_ENABLE_HR_CAL
    if (state == States::Calibrating) {
      HandleCalibrationData();
      count++;
    } else
#endif
    if (state == States::ForegroundMeasuring || state == States::BackgroundMeasuring) {
      const bool doneBgBurst = HandleSensorData();
      count++;
      if (doneBgBurst && state == States::BackgroundMeasuring) {
        FinishBackgroundBurst();
        StopMeasurement();
        state = BackgroundMeasurementInterval().has_value() ? States::Waiting : States::Disabled;
      }
    }
  }
}

void HeartRateTask::PushMessage(HeartRateTask::Messages msg) {
  BaseType_t xHigherPriorityTaskWoken = pdFALSE;
  xQueueSendFromISR(messageQueue, &msg, &xHigherPriorityTaskWoken);
  portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}

void HeartRateTask::StartMeasurement() {
  agcLevel = Drivers::Hrs3300::DefaultAgcLevel;
  agcHighCount = 0;
  agcLowCount = 0;
  agcCooldownSamples = 12; // Wait 0.48s after sensor enable before AGC adjusts
  heartRateSensor.SetAgcLevel(agcLevel);
  heartRateSensor.Enable();
  ppg.Reset(true);
  vTaskDelay(pdMS_TO_TICKS(50));
  measurementSucceeded = false;
  bgOffWristCount = 0;
  burstSum = 0;
  burstCount = 0;
  count = 0;
  measurementStartTime = xTaskGetTickCount();
}

void HeartRateTask::FinishBackgroundBurst() {
  const TickType_t now = xTaskGetTickCount();
  const auto period = BackgroundMeasurementInterval();
  if (period.has_value() && period.value() > backgroundMeasurementTimeLimit + pdMS_TO_TICKS(2000) &&
      (now - measurementStartTime) < backgroundMeasurementTimeLimit) {
    lastMeasurementTime = measurementStartTime;
  } else {
    lastMeasurementTime = now;
  }
}

void HeartRateTask::StopMeasurement() {
  if (burstCount > 0U) {
    const uint32_t avg = (burstSum + (burstCount / 2U)) / burstCount;
    controller.SetLastBurstAvg(static_cast<uint8_t>(avg > 255U ? 255U : avg));
  }
  controller.SetStopped();
  heartRateSensor.Disable();
  ppg.Reset(true);
  vTaskDelay(pdMS_TO_TICKS(50));
}

void HeartRateTask::UpdateAgc(uint16_t hrs, uint16_t als) {
  if (agcCooldownSamples > 0) {
    agcCooldownSamples--;
    return;
  }

  // Empirical HRS3300 14-bit behavior:
  //   1. ADC ceiling: HRS + ALS rails at 16383
  //   2. Pre-PGA photodiode cliff: HRS / HGAIN compresses hard above ~3500
  // Keep both HRS + ALS <= 12500 and HRS / HGAIN <= 2900.
  const uint32_t totalCounts = static_cast<uint32_t>(hrs) + static_cast<uint32_t>(als);
  const uint32_t gain = Drivers::Hrs3300::AgcGainMult[agcLevel];
  const uint32_t maxPreGainHrs = 2900U * gain;
  const bool tooHigh = (totalCounts > 12500U) || (hrs > maxPreGainHrs);
  const bool tooLow = (hrs < 2200U) && (hrs > 120U) && (hrs < (1400U * gain));

  if (tooHigh && agcLevel > 0) {
    agcLowCount = 0;
    if (++agcHighCount >= 8U) { // 0.32s sustained near-saturation -> step down
      agcLevel--;
      agcHighCount = 0;
      agcCooldownSamples = 75; // 3.0s hysteresis
      heartRateSensor.SetAgcLevel(agcLevel);
      ppg.NotifyGainChanged();
    }
  } else if (tooLow && (agcLevel + 1U) < Drivers::Hrs3300::NumAgcLevels) {
    agcHighCount = 0;
    if (++agcLowCount >= 25U) { // 1.0s sustained weak on-wrist signal -> step up
      agcLevel++;
      agcLowCount = 0;
      agcCooldownSamples = 75; // 3.0s hysteresis
      heartRateSensor.SetAgcLevel(agcLevel);
      ppg.NotifyGainChanged();
    }
  } else {
    agcHighCount = 0;
    agcLowCount = 0;
  }
}

#ifdef PINETIME_ENABLE_HR_CAL
void HeartRateTask::StartCalibrationMeasurement() {
  activePresetId = controller.CalPresetId();
  if (activePresetId >= Controllers::NumHrCalPresets) {
    activePresetId = 0;
  }
  const auto& preset = Controllers::HrCalPresets[activePresetId];
  activeSamplePeriodMs = preset.samplePeriodMs;

  heartRateSensor.Disable();
  if (activePresetId == Controllers::HrCalPresetAutoAgc) {
    agcLevel = Drivers::Hrs3300::DefaultAgcLevel;
    agcHighCount = 0;
    agcLowCount = 0;
    agcCooldownSamples = 12;
    heartRateSensor.SetAgcLevel(agcLevel);
  } else {
    heartRateSensor.ApplyConfig({preset.enableReg, preset.pDriverReg, preset.resReg, preset.hgainReg});
  }
  heartRateSensor.Enable();
  ppg.Reset(true);
  lastCalStockBpm = 0;
  vTaskDelay(pdMS_TO_TICKS(50));

  count = 0;
  calStartTick = xTaskGetTickCount();
  measurementStartTime = calStartTick;
  controller.SetCalibrating(true);
}

void HeartRateTask::StopCalibrationMeasurement() {
  heartRateSensor.Disable();
  heartRateSensor.RestoreDefaultConfig();
  ppg.Reset(true);
  activeSamplePeriodMs = Controllers::Ppg::deltaTms;
  lastCalStockBpm = 0;
  controller.SetCalibrating(false);
  vTaskDelay(pdMS_TO_TICKS(50));
}

void HeartRateTask::HandleCalibrationData() {
  const TickType_t now = xTaskGetTickCount();
  const uint32_t dtMs = static_cast<uint32_t>((static_cast<uint64_t>(now - calStartTick) * 1000ULL) / configTICK_RATE_HZ);
  const auto sensorData = heartRateSensor.ReadHrsAls();
  if (activePresetId == Controllers::HrCalPresetAutoAgc) {
    UpdateAgc(sensorData.hrs, sensorData.als);
  }

  const int16_t ax = motionController.X();
  const int16_t ay = motionController.Y();
  const int16_t az = motionController.Z();

  uint8_t flags = static_cast<uint8_t>((activePresetId & 0x07U) << 1U);
  if (activeSamplePeriodMs == Controllers::Ppg::deltaTms) {
    const int8_t offWrist = ppg.Preprocess(sensorData.hrs, sensorData.als, ax, ay, az);
    const int bpm = ppg.HeartRate();
    if (offWrist > 0) {
      flags |= 0x01U;
      ppg.Reset(true);
      lastCalStockBpm = 0;
    } else if (bpm == -1) {
      lastCalStockBpm = 0;
    } else if (bpm > 0) {
      lastCalStockBpm = static_cast<uint8_t>(bpm > 255 ? 255 : bpm);
    }
  }

  Controllers::HrCalSample sample {};
  sample.dtMs = dtMs;
  sample.hrs = sensorData.hrs;
  sample.als = sensorData.als;
  sample.ax = ax;
  sample.ay = ay;
  sample.az = az;
  sample.stockBpm = lastCalStockBpm;
  sample.flags = flags;
  controller.PushCalSample(sample);
}
#endif

bool HeartRateTask::HandleSensorData() {
  const auto sensorData = heartRateSensor.ReadHrsAls();
  UpdateAgc(sensorData.hrs, sensorData.als);

  const auto period = BackgroundMeasurementInterval();
  const bool isPeriodicBgBurst = (state == States::BackgroundMeasuring && period.has_value() && period.value() > 0);
  const TickType_t now = xTaskGetTickCount();

  const int8_t offWrist =
    ppg.Preprocess(sensorData.hrs, sensorData.als, motionController.X(), motionController.Y(), motionController.Z());
  int bpm = ppg.HeartRate();

  // Sustained off-wrist or blinding ambient light
  if (offWrist > 0) {
    ppg.Reset(true);
    controller.Update(Controllers::HeartRateController::States::NotEnoughData, 0);
    bpm = 0;
    valueCurrentlyShown = false;
    if (isPeriodicBgBurst) {
      if (++bgOffWristCount >= kBackgroundMaxOffWristTriggers || (now - measurementStartTime) >= backgroundMeasurementTimeLimit) {
        return true;
      }
    }
    return false;
  }

  // Lock lost or initial buffer fill
  if (bpm == -1) {
    // Keep DAQ buffer & HMM posterior warm so re-lock is fast once motion subsides
    bpm = 0;
    controller.Update(Controllers::HeartRateController::States::Running, bpm);
    valueCurrentlyShown = false;
  } else if (bpm == -2) {
    // Not enough data yet (initial 4.5s window)
    bpm = 0;
    if (!valueCurrentlyShown) {
      controller.Update(Controllers::HeartRateController::States::NotEnoughData, bpm);
    }
  }

  if (bpm != 0) {
    bgOffWristCount = 0;
    lastMeasurementTime = now;
    measurementSucceeded = true;
    valueCurrentlyShown = true;
    if (bpm > 0 && bpm <= 255) {
      burstSum += static_cast<uint32_t>(bpm);
      ++burstCount;
    }
    const float exactBpm = ppg.TrackedBpm();
    const uint16_t bpmTenth = (exactBpm > 0.0f) ? static_cast<uint16_t>(exactBpm * 10.0f + 0.5f) : static_cast<uint16_t>(bpm) * 10U;
    controller.Update(Controllers::HeartRateController::States::Running, bpm, bpmTenth);
    if (isPeriodicBgBurst && burstCount >= kBackgroundTargetSamples) {
      return true;
    }
    return false;
  }

  if (now - measurementStartTime >= backgroundMeasurementTimeLimit) {
    if (!measurementSucceeded) {
      controller.Update(Controllers::HeartRateController::States::Running, 0);
      valueCurrentlyShown = false;
    }
    if (isPeriodicBgBurst) {
      return true;
    }
    lastMeasurementTime = now;
  }
  return false;
}
