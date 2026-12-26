#pragma once
#include <cstdint>
#include <lvgl/src/lv_core/lv_obj.h>

namespace Pinetime {
  namespace Applications {
    namespace Screens {
      class BatteryIcon {
      public:
        explicit BatteryIcon(bool colorOnLowBattery);
        void Create(lv_obj_t* parent);

        void SetColor(lv_color_t);
        void SetBatteryPercentage(uint8_t percentage);
        lv_obj_t* GetObject();

        static const char* GetUnknownIcon();
        static const char* GetPlugIcon(bool isCharging);
        static lv_color_t ColorFromPercentage(int batteryPercent);

      private:
        lv_obj_t* batteryImg = nullptr;
        lv_obj_t* batteryTip = nullptr;
        lv_obj_t* batteryBody = nullptr;
        lv_obj_t* batteryJuice = nullptr;
        bool colorOnLowBattery = false;
      };
    }
  }
}
