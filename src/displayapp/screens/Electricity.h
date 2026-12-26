#pragma once

#include <cstdint>
#include <lvgl/lvgl.h>
#include "components/datetime/DateTimeController.h"
#include "components/fs/FS.h"
#include "components/motor/MotorController.h"
#include "displayapp/Controllers.h"
#include "displayapp/apps/Apps.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"

namespace Pinetime {
  namespace Applications {
    namespace Screens {
      class Electricity : public Screen {
      public:
        static constexpr const char* kPowerPath = "/power.dat";
        static constexpr uint32_t kPowerMagic = 0x31525750u; // "PWR1"
        static constexpr uint8_t kPowerVersion = 1;
        static constexpr uint16_t kUnavailableU16 = 0xFFFFu;
        static constexpr uint8_t kUnavailableLevel = 0xFFu;

        struct __attribute__((packed)) PowerHeader {
          uint32_t magic;
          uint8_t version;
          uint8_t meterCount;
          uint16_t reserved;
          uint32_t todayEpochDay;
          uint32_t payloadCrc32;
        };
        static_assert(sizeof(PowerHeader) == 16);

        struct __attribute__((packed)) PowerMeter {
          uint16_t pricesOre[48];
          uint8_t levels[48];
          uint16_t monthKwh;
          uint16_t monthCostKr;
          uint16_t peakHourCentiKwh;
          uint16_t reserved;
        };
        static_assert(sizeof(PowerMeter) == 152);

        struct __attribute__((packed)) PowerFile {
          PowerHeader hdr;
          PowerMeter meters[2];
        };
        static_assert(sizeof(PowerFile) == 320);

        Electricity(Controllers::FS& filesystem,
                    Controllers::DateTime& dateTimeController,
                    Controllers::MotorController& motorController);
        ~Electricity() override;

        void Refresh() override;
        bool OnTouchEvent(TouchEvents event) override;
        bool OnTouchEvent(uint16_t x, uint16_t y) override;

        lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
        void OnEvent(lv_obj_t* obj, lv_event_t event);

      private:
        void LoadFromFlash();
        void UpdateDayWindow();
        bool ScrubSparkline(lv_coord_t x, lv_coord_t y);
        uint16_t SlotOre(const PowerMeter& m, uint8_t vIdx) const;
        uint8_t SlotLevel(const PowerMeter& m, uint8_t vIdx) const;

        void DrawEmptyState(const lv_area_t* clipArea) const;
        void DrawTopPriceBar(const PowerMeter& m, const lv_area_t* clipArea) const;
        void DrawSparklineCard(const PowerMeter& m, const lv_area_t* clipArea) const;
        void DrawBestWindowCard(const PowerMeter& m, const lv_area_t* clipArea) const;
        void DrawMonthlyCard(const PowerMeter& m, const lv_area_t* clipArea) const;

        Controllers::FS& filesystem;
        Controllers::DateTime& dateTimeController;
        Controllers::MotorController& motorController;

        lv_obj_t* canvasObj = nullptr;
        lv_task_t* taskRefresh = nullptr;

        PowerFile file {};
        uint8_t lastSeenMinute = 0xFFu;
        uint8_t emptyRetryTicks = 0;
        uint8_t curHour = 0;
        uint8_t dayBaseOffset = 0;
        uint8_t activeMeter = 0;
        int8_t selectedHour = -1;
        bool fileValid = false;
        bool dataActive = false;
        bool viewingTomorrow = false;
        bool swipeActive = false;
      };
    }

    template <>
    struct AppTraits<Apps::Electricity> {
      static constexpr Apps app = Apps::Electricity;
      static constexpr const char* icon = Screens::Symbols::bolt;

      static Screens::Screen* Create(AppControllers& controllers) {
        return new Screens::Electricity(controllers.filesystem,
                                        controllers.dateTimeController,
                                        controllers.motorController);
      }

      static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
        return true;
      }
    };
  }
}
