#pragma once

#include <atomic>
#include <cstdint>
#include <components/ble/HeartRateService.h>
#ifdef PINETIME_ENABLE_HR_CAL
  #include <array>
  #include <cstddef>
  #include <components/heartrate/HeartRateCalTypes.h>
#endif

namespace Pinetime {
  namespace Applications {
    class HeartRateTask;
  }

  namespace System {
    class SystemTask;
  }

  namespace Controllers {
    class HeartRateController {
    public:
      enum class States : uint8_t { Stopped, NotEnoughData, NoTouch, Running };
      using SampleCallback = void (*)(void* ctx, uint16_t bpmTenth);

#ifdef PINETIME_ENABLE_HR_CAL
      static constexpr size_t CalRingCapacity = 64;
#endif

      HeartRateController() = default;
      void Enable();
      void Disable();
      void Update(States newState, uint8_t heartRate, uint16_t bpmTenth = 0);

      void SetKeepRunningWhileSleeping(bool keepRunning);
      bool KeepRunningWhileSleeping() const {
        return keepRunningWhileSleeping.load(std::memory_order_acquire);
      }

      void SetLastBurstAvg(uint8_t avg) {
        lastBurstAvg.store(avg, std::memory_order_release);
      }
      uint8_t LastBurstAvg() const {
        return lastBurstAvg.load(std::memory_order_acquire);
      }
      void SetStopped() {
        state = States::Stopped;
      }
      void RefreshInterval();

      void SetSampleCallback(SampleCallback cb, void* ctx);

#ifdef PINETIME_ENABLE_HR_CAL
      void StartCalibration(uint8_t presetId);
      void StopCalibration();
      bool PushCalSample(const HrCalSample& sample);
      bool PopCalSample(HrCalSample& sample);
      void SetCalibrating(bool active) {
        calibrating.store(active, std::memory_order_release);
      }
      bool IsCalibrating() const {
        return calibrating.load(std::memory_order_acquire);
      }
      uint8_t CalPresetId() const {
        return calPresetId.load(std::memory_order_acquire);
      }
      uint32_t CalDroppedSamples() const {
        return calDropped.load(std::memory_order_acquire);
      }
#endif

      void SetHeartRateTask(Applications::HeartRateTask* task);

      States State() const {
        return state;
      }

      uint8_t HeartRate() const {
        return heartRate;
      }

      void SetService(Pinetime::Controllers::HeartRateService* service);

    private:
      Applications::HeartRateTask* task = nullptr;
      States state = States::Stopped;
      uint8_t heartRate = 0;
      std::atomic<uint8_t> lastBurstAvg {0};
      Pinetime::Controllers::HeartRateService* service = nullptr;
      std::atomic<bool> keepRunningWhileSleeping {false};
      std::atomic<SampleCallback> sampleCallback {nullptr};
      void* sampleCallbackCtx = nullptr;

#ifdef PINETIME_ENABLE_HR_CAL
      std::array<HrCalSample, CalRingCapacity> calRing {};
      std::atomic<uint16_t> calHead {0};
      std::atomic<uint16_t> calTail {0};
      std::atomic<uint32_t> calDropped {0};
      std::atomic<uint8_t> calPresetId {0};
      std::atomic<bool> calibrating {false};
#endif
    };
  }
}