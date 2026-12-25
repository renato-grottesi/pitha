#pragma once

#include <cstdint>
#include <lvgl/lvgl.h>
#include "displayapp/screens/Screen.h"
#include "components/breathe/BreatheController.h"
#include "components/datetime/DateTimeController.h"
#include "components/ble/HomeAssistantService.h"
#include "components/ble/SimpleWeatherService.h"

namespace Pinetime {
  namespace Controllers {
    class Battery;
    class Ble;
    class AlarmController;
    class Settings;
    class HeartRateController;
    class MotionController;
  }

  namespace Applications {
    class DisplayApp;

    namespace Screens {
      class AtAGlance : public Screen {
      public:
        enum class Region : uint8_t {
          None = 0,
          Weather,
          Steps,
          Heart,
          Home,
          Breathe,
          Alarm,
        };

        AtAGlance(DisplayApp* app,
                  Controllers::DateTime& dateTimeController,
                  const Controllers::Battery& batteryController,
                  const Controllers::Ble& bleController,
                  const Controllers::AlarmController& alarmController,
                  Controllers::Settings& settingsController,
                  Controllers::HeartRateController& heartRateController,
                  Controllers::MotionController& motionController,
                  const Controllers::SimpleWeatherService* weatherService,
                  const Controllers::HomeAssistantService* haService,
                  const Controllers::BreatheController& breatheController);
        ~AtAGlance() override;

        void Refresh() override;
        lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
        void OnEvent(lv_obj_t* obj, lv_event_t event);

      private:
        void UpdateAll(bool force);
        void UpdateTopBar(bool force);
        void UpdateWeatherCard(bool force);
        void UpdateStepsCard(bool force);
        void UpdateHeartCard(bool force);
        void UpdateHomeCard(bool force);
        void UpdateBottomPill(bool force);

        void InvalidateRegion(Region region);
        void SetPressedRegion(Region region);

        DisplayApp* app;
        Controllers::DateTime& dateTimeController;
        const Controllers::Battery& batteryController;
        const Controllers::Ble& bleController;
        const Controllers::AlarmController& alarmController;
        Controllers::Settings& settingsController;
        Controllers::HeartRateController& heartRateController;
        Controllers::MotionController& motionController;
        const Controllers::SimpleWeatherService* weatherService;
        const Controllers::HomeAssistantService* haService;
        const Controllers::BreatheController& breatheController;

        // Single custom-drawn object to keep FreeRTOS heap usage minimal.
        lv_obj_t* canvasObj = nullptr;
        lv_task_t* taskRefresh = nullptr;

        Region pressedRegion = Region::None;
        Region clickRegion = Region::None;

        // Static text buffers (avoids dynamic LVGL label string allocations).
        char dateBuf[16] {};
        char battBuf[6] {"--%"};
        char weatherTempBuf[8] {};
        char weatherRangeBuf[16] {};
        char weatherLocBuf[16] {};
        char stepsBuf[12] {"0"};
        char heartBuf[4] {"--"};
        char homeTempBuf[8] {};
        char homeLightsBuf[8] {};
        char breatheBuf[16] {};
        char alarmBuf[8] {"Off"};

        const char* weatherIconSym = nullptr;
        lv_color_t battColor {};
        lv_color_t battTextColor {};
        lv_color_t weatherIconColor {};
        lv_color_t weatherTempColor {};
        int16_t battFillW = 0;
        uint16_t stepsRatio = 0;

        // Cached dirty state
        uint32_t lastDateKey = 0;
        bool lastTopH12 = false;
        bool lastBleConnected = false;
        uint8_t lastBattPct = 255;
        bool lastPowerPresent = false;
        bool lastIsCharging = false;

        uint32_t lastHourlyVersion = 0;
        bool lastHasWeather = false;
        int16_t lastWeatherTempX10 = 0x7FFF;
        uint8_t lastWeatherIcon = 255;
        bool lastWeatherNight = false;
        bool lastImperial = false;
        int16_t lastMinC = 0x7FFF;
        int16_t lastMaxC = 0x7FFF;
        char lastLocation[16] {};

        uint32_t lastSteps = 0xFFFFFFFFU;
        uint32_t lastStepsGoal = 0;
        bool stepsGoalMet = false;

        uint8_t lastHr = 255;
        uint8_t lastHrAvg = 255;
        bool lastHrActive = false;

        uint32_t lastHaTempsVer = 0;
        uint32_t lastHaThermVer = 0;
        uint32_t lastHaLightsVer = 0;
        bool lastHomeImperial = false;
        bool lastHasIndoor = false;
        int16_t lastIndoorX10 = 0x7FFF;
        uint8_t lastLightsOn = 255;

        uint16_t lastStreak = 0xFFFFU;
        uint32_t lastMindfulMin = 0xFFFFFFFFU;
        uint16_t lastSessions = 0xFFFFU;

        bool lastAlarmEnabled = false;
        uint8_t lastAlarmH = 255;
        uint8_t lastAlarmM = 255;
        bool lastH12 = false;
      };
    }
  }
}
