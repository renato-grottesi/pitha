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
      class Stocks : public Screen {
      public:
        static constexpr const char* kStocksPath = "/stocks.dat";
        static constexpr uint32_t kStocksMagic = 0x314B5453u; // "STK1"
        static constexpr uint8_t kStocksVersion = 1;
        static constexpr uint8_t kMaxStocks = 5;
        static constexpr uint32_t kUnavailablePrice = 0xFFFFFFFFu;
        static constexpr int16_t kUnavailablePct = -32768;

        struct __attribute__((packed)) StockHeader {
          uint32_t magic;
          uint8_t version;
          uint8_t count;
          uint16_t reserved;
          uint32_t updatedEpoch;
          uint32_t payloadCrc32;
        };
        static_assert(sizeof(StockHeader) == 16);

        struct __attribute__((packed)) StockEntry {
          char shortName[6];    // NUL-terminated <= 5 chars, e.g. "GOOG", "ARM", "NVDA", "AAPL", "MSFT"
          char fullName[10];    // NUL-terminated <= 9 chars, e.g. "Google", "Arm", "Nvidia", "Apple", "Microsoft"
          uint32_t priceCents;  // USD cents (e.g. 29291 = $292.91), 0xFFFFFFFF = unavailable
          int16_t pctTenths[4]; // [0]=1d, [1]=7d, [2]=30d, [3]=365d in 0.1% units, -32768 = unavailable
        };
        static_assert(sizeof(StockEntry) == 28);

        struct __attribute__((packed)) StockFile {
          StockHeader hdr;
          StockEntry entries[kMaxStocks];
        };
        static_assert(sizeof(StockFile) == 156);

        Stocks(Controllers::FS& filesystem,
               Controllers::DateTime& dateTimeController,
               Controllers::MotorController& motorController);
        ~Stocks() override;

        void Refresh() override;

        lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
        void OnEvent(lv_obj_t* obj, lv_event_t event);

      private:
        void LoadFromFlash();
        void DrawEmptyState(const lv_area_t* clipArea) const;
        void DrawTopBar(const lv_area_t* clipArea) const;
        void DrawTable(const lv_area_t* clipArea) const;

        Controllers::FS& filesystem;
        Controllers::DateTime& dateTimeController;
        Controllers::MotorController& motorController;

        lv_obj_t* canvasObj = nullptr;
        lv_task_t* taskRefresh = nullptr;

        StockFile file {};
        uint8_t lastSeenMinute = 0xFFu;
        uint8_t emptyRetryTicks = 0;
        int8_t selectedRow = -1;
        bool fileValid = false;
      };
    }

    template <>
    struct AppTraits<Apps::Stocks> {
      static constexpr Apps app = Apps::Stocks;
      static constexpr const char* icon = Screens::Symbols::list;

      static Screens::Screen* Create(AppControllers& controllers) {
        return new Screens::Stocks(controllers.filesystem,
                                   controllers.dateTimeController,
                                   controllers.motorController);
      }

      static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
        return true;
      }
    };
  }
}
