#pragma once

#include <FreeRTOS.h>
#include <task.h>
#include <lvgl/lvgl.h>
#include <chrono>
#include <cstdint>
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

      class WatchFacePolygons : public Screen {
      public:
        WatchFacePolygons(Controllers::DateTime& dateTimeController,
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
        ~WatchFacePolygons() override;

        void Refresh() override;
        void OnDisplaySleep() override;
        void OnDisplayWake() override;

        void ClearMaskBuffer(lv_obj_t* obj, const lv_area_t* clipArea);
        void DrawColorSplit(lv_obj_t* obj, const lv_area_t* clipArea);

      private:
        void StepShapes(uint32_t dtMs);
        void InvalidateMovingPolygons();

        // Positions in Q8 fixed-point (256 = 1 px); velocities are per 100 ms (matching original speed)
        int32_t quadX = 58 * 256;
        int32_t quadY = 60 * 256;
        int32_t quadVx = 46 * 16;
        int32_t quadVy = 32 * 16;
        int32_t quadAngleQ8 = 15 * 256;

        int32_t hexX = 182 * 256;
        int32_t hexY = 178 * 256;
        int32_t hexVx = -38 * 16;
        int32_t hexVy = -49 * 16;
        int32_t hexAngleQ8 = 40 * 256;

        int32_t triX = 178 * 256;
        int32_t triY = 64 * 256;
        int32_t triVx = -44 * 16;
        int32_t triVy = 31 * 16;
        int32_t triAngleQ8 = 85 * 256;

        lv_point_t quadPts[4] {};
        lv_point_t hexPts[6] {};
        lv_point_t triPts[3] {};
        lv_point_t prevQuadPts[4] {};
        lv_point_t prevHexPts[6] {};
        lv_point_t prevTriPts[3] {};

        int16_t quadMinY = 0;
        int16_t quadMaxY = 239;
        int16_t hexMinY = 0;
        int16_t hexMaxY = 239;
        int16_t triMinY = 0;
        int16_t triMaxY = 239;

        bool hasPrevBounds = false;
        bool hasUnreadNotif = false;
        TickType_t lastStepTick = 0;
        bool isSleeping = false;

        lv_obj_t* bgObject;
        lv_obj_t* labelHour;
        lv_obj_t* labelMinute;

        Utility::DirtyValue<std::chrono::time_point<std::chrono::system_clock, std::chrono::minutes>> currentDateTime {};

        Controllers::DateTime& dateTimeController;
        Controllers::NotificationManager& notificationManager;
        Controllers::Settings& settingsController;

        lv_task_t* taskRefresh;
      };
    }

    template <>
    struct WatchFaceTraits<WatchFace::Polygons> {
      static constexpr WatchFace watchFace = WatchFace::Polygons;
      static constexpr const char* name = "Polygons";

      static Screens::Screen* Create(AppControllers& controllers) {
        return new Screens::WatchFacePolygons(controllers.dateTimeController,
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
