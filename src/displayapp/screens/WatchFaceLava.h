#pragma once

#include <FreeRTOS.h>
#include <task.h>
#include <lvgl/lvgl.h>
#include <chrono>
#include <cstdint>
#include <optional>
#include "displayapp/apps/Apps.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/Controllers.h"
#include "components/datetime/DateTimeController.h"
#include "components/ble/SimpleWeatherService.h"
#include "utility/DirtyValue.h"

namespace Pinetime {
  namespace Controllers {
    class Settings;
    class Battery;
    class Ble;
    class NotificationManager;
    class HeartRateController;
    class MotionController;
    class PomodoroController;
  }

  namespace Applications {
    namespace Screens {

      class WatchFaceLava : public Screen {
      public:
        WatchFaceLava(Controllers::DateTime& dateTimeController,
                      const Controllers::Battery& batteryController,
                      const Controllers::Ble& bleController,
                      const Controllers::AlarmController& alarmController,
                      Controllers::Timer& timerController,
                      Controllers::StopWatchController& stopWatchController,
                      Controllers::PomodoroController& pomodoroController,
                      Controllers::NotificationManager& notificationManager,
                      Controllers::Settings& settingsController,
                      Controllers::HeartRateController& heartRateController,
                      Controllers::MotionController& motionController,
                      Controllers::SimpleWeatherService& weatherService);
        ~WatchFaceLava() override;

        void Refresh() override;
        bool OnTouchEvent(TouchEvents event) override;
        void OnDisplaySleep() override;
        void OnDisplayWake() override;

        void DrawFrame(lv_obj_t* obj, const lv_area_t* clipArea);

      private:
        static constexpr int MaxPrims = 5;
        static constexpr int MaxBlobs = 4;
        static constexpr int MaxLobes = 4;

        // Compact 36-byte unified arc/capsule stroke (zero dynamic SDF cache needed!)
        struct PreStroke {
          bool isArc;
          int8_t arcSign; // +1 or -1 for arc apex normal direction
          float r;
          union {
            struct {
              float x0, y0, dx, dy, invLen2;
            } line;
            struct {
              float cx, cy, arcR;
              float tx, ty;
              float endX, endY; // arcR * sinH, arcR * cosH
            } arc;
          };
        };

        struct PreparedDigit {
          float cx, cy;
          float segK;
          uint8_t count;
          PreStroke prims[MaxPrims];
        };

        struct SubLobe {
          float ox, oy, r;
        };

        struct LavaBlob {
          bool active;
          bool hadPrevArea;
          uint8_t colorIdx;
          uint8_t lobeCount;
          float x, y;
          float baseX;
          float vy;
          float swayAmp;
          float swayFreq;
          float baseR;
          float phase;
          float wobbleSpeed;
          float cooldownSec;
          SubLobe lobes[MaxLobes];
          float minX, maxX, minY, maxY;
          lv_area_t prevArea;
          lv_area_t currArea;
        };

        uint32_t NextRand();
        float RandRange(float lo, float hi);

        void PrepareDigit(int qIdx, uint8_t dFrom, uint8_t dTo, float morphT);
        float EvalDigitSdf(const PreparedDigit& d, float px, float py) const;

        void InitBlobs();
        void SpawnBlob(LavaBlob& b, float startY);
        void UpdateBlobLobes(LavaBlob& b);
        void StepAnimation(float dtSec);

        void UpdateTimeDigits(bool animate);
        void SetInfoOverlayVisible(bool visible);
        void RefreshInfoOverlay(bool forceUpdate);

        // Zero-cache direct 5-primitive digits (~800 B total, zero extra malloc!)
        PreparedDigit digits[4] {};
        uint8_t fromDigit[4] {0, 0, 0, 0};
        uint8_t toDigit[4] {0, 0, 0, 0};
        bool morphActive[4] {false, false, false, false};
        TickType_t morphStartTick[4] {0, 0, 0, 0};
        bool digitsInitialized = false;

        LavaBlob blobs[MaxBlobs] {};
        uint32_t rngState = 0x51A7C0DEu;
        uint8_t lastColorIdx = 0;
        float animTimeSec = 0.0f;
        TickType_t lastStepTick = 0;
        bool needFullInvalidate = true;

        bool infoVisible = false;
        bool isSleeping = false;
        TickType_t lastTapTick = 0;

        lv_obj_t* bgObject;

        // Tap-to-reveal overlay widgets (same clean pattern as WatchFacePolygons)
        lv_obj_t* topPanel;
        lv_obj_t* notificationIcon;
        lv_obj_t* servicesIcons;
        lv_obj_t* bleIcon;
        lv_obj_t* batteryValue;
        lv_obj_t* labelDateWeek;

        lv_obj_t* bottomPanel;
        lv_obj_t* stepIcon;
        lv_obj_t* stepValue;
        lv_obj_t* heartbeatIcon;
        lv_obj_t* heartbeatValue;
        lv_obj_t* weatherIcon;
        lv_obj_t* weatherValue;

        Utility::DirtyValue<uint8_t> batteryPercentRemaining {};
        Utility::DirtyValue<bool> powerPresent {};
        Utility::DirtyValue<bool> bleState {};
        Utility::DirtyValue<bool> alarmEnabled {};
        Utility::DirtyValue<bool> timerRunning {};
        Utility::DirtyValue<bool> stopWatchRunning {};
        Utility::DirtyValue<bool> pomodoroRunning {};
        Utility::DirtyValue<bool> notificationState {};
        Utility::DirtyValue<uint32_t> stepCount {};
        Utility::DirtyValue<uint8_t> heartbeat {};
        Utility::DirtyValue<bool> heartbeatRunning {};
        Utility::DirtyValue<std::chrono::time_point<std::chrono::system_clock, std::chrono::minutes>> currentDateTime {};
        Utility::DirtyValue<std::chrono::time_point<std::chrono::system_clock, std::chrono::days>> currentDate {};
        Utility::DirtyValue<std::optional<Controllers::SimpleWeatherService::CurrentWeather>> currentWeather {};

        Controllers::DateTime& dateTimeController;
        const Controllers::Battery& batteryController;
        const Controllers::Ble& bleController;
        const Controllers::AlarmController& alarmController;
        Controllers::Timer& timerController;
        Controllers::StopWatchController& stopWatchController;
        Controllers::PomodoroController& pomodoroController;
        Controllers::NotificationManager& notificationManager;
        Controllers::Settings& settingsController;
        Controllers::HeartRateController& heartRateController;
        Controllers::MotionController& motionController;
        Controllers::SimpleWeatherService& weatherService;

        lv_task_t* taskRefresh;
      };
    }

    template <>
    struct WatchFaceTraits<WatchFace::Lava> {
      static constexpr WatchFace watchFace = WatchFace::Lava;
      static constexpr const char* name = "Lava";

      static Screens::Screen* Create(AppControllers& controllers) {
        return new Screens::WatchFaceLava(controllers.dateTimeController,
                                          controllers.batteryController,
                                          controllers.bleController,
                                          controllers.alarmController,
                                          controllers.timer,
                                          controllers.stopWatchController,
                                          controllers.pomodoroController,
                                          controllers.notificationManager,
                                          controllers.settingsController,
                                          controllers.heartRateController,
                                          controllers.motionController,
                                          *controllers.weatherController);
      }

      static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
        return true;
      }
    };
  }
}
