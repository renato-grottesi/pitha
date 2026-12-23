#pragma once

#include <lvgl/lvgl.h>
#include <cstdint>
#include "displayapp/apps/Apps.h"
#include "displayapp/Controllers.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"

namespace Pinetime::Applications {
  namespace Screens {
    class SolarCompass : public Screen {
    public:
      struct SolarData {
        float azimuthDeg = 0.0f;   // 0=N, 90=E, 180=S, 270=W
        float altitudeDeg = 0.0f;  // < 0 means below horizon
        int16_t sunriseMin = -1;   // minutes from midnight (0..1439) or -1
        int16_t sunsetMin = -1;    // minutes from midnight (0..1439) or -1
      };

      struct Config {
        int16_t latX10 = 460;       // 0.1 deg (-800..800), positive=North
        int16_t solarOffsetMin = 0; // 4*lon_deg - utc_offset_min (-720..720)
        bool haSynced = false;      // true if currently matching HA location
      };

      SolarCompass(Controllers::DateTime& dateTimeController,
                   Controllers::MotionController& motionController,
                   Controllers::MotorController& motorController,
                   Controllers::FS& filesystem,
                   Controllers::HomeAssistantService* haService,
                   Controllers::SimpleWeatherService* weatherService);
      ~SolarCompass() override;

      void Refresh() override;
      bool OnButtonPushed() override;

      lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
      void OnEvent(lv_obj_t* obj, lv_event_t event);

      // Pure astronomy helpers (exposed for host unit tests)
      static uint16_t DayOfYear(uint16_t year, uint8_t month, uint8_t day);
      static SolarData ComputeSolar(uint16_t doy, float hourLocal, float latDeg, int16_t solarOffsetMin);
      static const char* Cardinal16(float azDeg);

      // Persists HA-synced latitude/DST offset to /compass.dat when SPI flash is awake.
      static void FlushHaSync(Controllers::HomeAssistantService* haService, Controllers::FS& filesystem);

    private:
      enum class View : uint8_t {
        Compass = 0,
        Settings,
      };

      void LoadConfig();
      void SaveConfig();
      void ApplyHaSyncIfNew(bool allowSave);
      bool UpdateSolar(bool force);
      void DrawCompassView(const lv_area_t* clipArea);
      void DrawNoSunView(const lv_area_t* clipArea);
      void DrawSettingsView(const lv_area_t* clipArea);
      void HandleTap(lv_coord_t x, lv_coord_t y);

      Controllers::DateTime& dateTime;
      Controllers::MotionController& motion;
      Controllers::MotorController& motor;
      Controllers::FS& fs;
      Controllers::HomeAssistantService* ha;
      Controllers::SimpleWeatherService* weather;

      lv_obj_t* canvasObj = nullptr;
      lv_task_t* taskRefresh = nullptr;

      Config cfg {};
      SolarData solar {};
      View currentView = View::Compass;

      int32_t filterX = 0;
      int32_t filterY = 0;
      int8_t lastBubbleDx = 0;
      int8_t lastBubbleDy = 0;
      bool lastFlat = false;
      uint8_t lastHour = 255;
      uint8_t lastMin = 255;
      uint8_t lastDay = 255;
      uint32_t seenSolarVersion = 0;
    };
  }

  template <>
  struct AppTraits<Apps::SolarCompass> {
    static constexpr Apps app = Apps::SolarCompass;
    static constexpr const char* icon = Screens::Symbols::sun;

    static Screens::Screen* Create(AppControllers& controllers) {
      return new Screens::SolarCompass(controllers.dateTimeController,
                                       controllers.motionController,
                                       controllers.motorController,
                                       controllers.filesystem,
                                       controllers.haService,
                                       controllers.weatherController);
    }

    static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
      return true;
    }
  };
}
