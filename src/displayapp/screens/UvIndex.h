#pragma once

#include <cstdint>
#include <lvgl/lvgl.h>
#include "components/datetime/DateTimeController.h"
#include "components/fs/FS.h"
#include "displayapp/Controllers.h"
#include "displayapp/apps/Apps.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"

namespace Pinetime {
  namespace Applications {
    namespace Screens {
      class UvIndex : public Screen {
      public:
        static constexpr const char* kUvPath = "/uv.dat";
        static constexpr uint32_t kUvMagic = 0x31495655u; // "UVI1"
        static constexpr uint8_t kUvVersion = 1;
        static constexpr uint8_t kUnavailableU8 = 0xFFu;
        static constexpr uint8_t kAlertThresholdTenths = 40u; // UV 4.0+

        struct __attribute__((packed)) UvHeader {
          uint32_t magic;
          uint8_t version;
          uint8_t flags;
          uint16_t reserved;
          uint32_t todayEpochDay;
          uint32_t payloadCrc32;
        };
        static_assert(sizeof(UvHeader) == 16);

        struct __attribute__((packed)) UvPayload {
          uint8_t uvTenths[48];
          uint8_t clearTenths[48];
        };
        static_assert(sizeof(UvPayload) == 96);

        struct __attribute__((packed)) UvFile {
          UvHeader hdr;
          UvPayload data;
        };
        static_assert(sizeof(UvFile) == 112);

        static uint8_t ClassifyUvLevel(uint8_t tenths);

        UvIndex(Controllers::FS& filesystem, Controllers::DateTime& dateTimeController);
        ~UvIndex() override;

        void Refresh() override;
        bool OnTouchEvent(TouchEvents event) override;
        bool OnTouchEvent(uint16_t x, uint16_t y) override;

        lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
        void OnEvent(lv_obj_t* obj, lv_event_t event);

      private:
        void LoadFromFlash();
        void UpdateDayWindow();
        bool ScrubSparkline(lv_coord_t x, lv_coord_t y);
        uint8_t SlotUv(uint8_t vIdx) const;
        uint8_t SlotClear(uint8_t vIdx) const;

        void DrawTopBar(const lv_area_t* clipArea) const;
        void DrawSparklineCard(const lv_area_t* clipArea) const;
        void DrawProtectionCard(const lv_area_t* clipArea) const;
        void DrawSummaryCard(const lv_area_t* clipArea) const;

        Controllers::FS& filesystem;
        Controllers::DateTime& dateTimeController;

        lv_obj_t* canvasObj = nullptr;
        lv_task_t* taskRefresh = nullptr;

        UvFile file {};
        uint8_t lastSeenMinute = 0xFFu;
        uint8_t emptyRetryTicks = 0;
        uint8_t curHour = 0;
        uint8_t dayBaseOffset = 0;
        int8_t selectedHour = -1;
        bool fileValid = false;
        bool dataActive = false;
        bool viewingTomorrow = false;
        bool swipeActive = false;
      };
    }

    template <>
    struct AppTraits<Apps::UvIndex> {
      static constexpr Apps app = Apps::UvIndex;
      static constexpr const char* icon = Screens::Symbols::sun;

      static Screens::Screen* Create(AppControllers& controllers) {
        return new Screens::UvIndex(controllers.filesystem, controllers.dateTimeController);
      }

      static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
        return true;
      }
    };
  }
}
