#pragma once

#include <cstdint>
#include <FreeRTOS.h>
#include <lvgl/lvgl.h>

#include "components/tamagotchi/PetController.h"
#include "displayapp/apps/Apps.h"
#include "displayapp/Controllers.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"

namespace Pinetime {
  namespace Controllers {
    class Battery;
    class DateTime;
    class FS;
    class HomeAssistantService;
    class LucidController;
    class MotorController;
    class NotificationManager;
    class Settings;
    class SimpleWeatherService;
  }

  namespace System {
    class SystemTask;
  }

  namespace Applications {
    namespace Screens {
      class Tamagotchi : public Screen {
      public:
        static constexpr const char* kResPath = "/tama_res.dat";
        static constexpr uint32_t kResMagic = 0x31524D54u; // "TMR1"
        static constexpr uint8_t kResVersion = 1;
        static constexpr uint8_t kPaletteCount = 8;      // 0..5 species, 6 egg, 7 tomb
        static constexpr uint8_t kFramesPerSpecies = 5;  // 0=Idle1, 1=Idle2, 2=Happy, 3=Stressed, 4=Sleeping
        static constexpr uint8_t kSpriteEgg = 30;        // palette 6
        static constexpr uint8_t kSpriteTombHalo = 31;   // palette 7
        static constexpr uint8_t kSpriteTombPlain = 32;  // palette 7
        static constexpr uint8_t kTotalSprites = 33;
        static constexpr uint16_t kSpriteBytes = 512;    // 32x32 @ 4bpp

        struct __attribute__((packed)) ResHeader {
          uint32_t magic;
          uint8_t version;
          uint8_t paletteCount;
          uint8_t spriteCount;
          uint8_t reserved;
          uint32_t payloadCrc32;
          uint32_t reserved2;
        };
        static_assert(sizeof(ResHeader) == 16, "ResHeader must be 16 bytes");

        Tamagotchi(Controllers::PetController& petController,
                   Controllers::DateTime& dateTimeController,
                   const Controllers::Battery& batteryController,
                   Controllers::Settings& settingsController,
                   Controllers::NotificationManager& notificationManager,
                   Controllers::MotorController& motorController,
                   Controllers::FS& fs,
                   Controllers::LucidController* lucidController,
                   Controllers::SimpleWeatherService* weatherService,
                   Controllers::HomeAssistantService* haService,
                   System::SystemTask* systemTask);
        ~Tamagotchi() override;

        void Refresh() override;
        bool OnTouchEvent(TouchEvents event) override;
        bool OnButtonPushed() override;

        void OnUiEvent(lv_obj_t* obj, lv_event_t event);
        void DrawCanvas(lv_obj_t* obj, const lv_area_t* clipArea);

      private:
        enum class View : uint8_t {
          Habitat = 0,
          Stats = 1,
          Memorial = 2,
          History = 3,
        };

        void SwitchView(View next);
        void BuildCurrentView();
        void RefreshHabitat();
        void RefreshStats();
        void CheckResourcePack();
        bool LoadSprite(uint8_t paletteIdx, uint8_t spriteIdx);
        uint32_t CurrentUnix() const;
        bool HasIndoorTemp(int16_t& outTempX10) const;

        Controllers::PetController& petController;
        Controllers::DateTime& dateTimeController;
        const Controllers::Battery& batteryController;
        Controllers::Settings& settingsController;
        Controllers::NotificationManager& notificationManager;
        Controllers::MotorController& motorController;
        Controllers::FS& fs;
        Controllers::LucidController* lucidController;
        Controllers::SimpleWeatherService* weatherService;
        Controllers::HomeAssistantService* haService;
        System::SystemTask* systemTask;

        View view = View::Habitat;
        Controllers::PetController::Stage renderedStage = Controllers::PetController::Stage::Egg;

        // Current active 32x32 4bpp frame + 16-color RGB565 palette (~544 B RAM)
        bool resChecked = false;
        bool resValid = false;
        uint8_t loadedSpriteIdx = 0xFFu;
        uint8_t loadedPaletteIdx = 0xFFu;
        lv_color_t activePalette[16] {};
        uint8_t activePixels[kSpriteBytes] {};

        // Transient UI state
        uint8_t animPhase = 0;
        TickType_t toastUntilTick = 0;
        TickType_t nextResRetryTick = 0;
        char toastBuf[24] {};

        // Active screen widgets (rebuilt cleanly on view switch)
        lv_obj_t* btnBack = nullptr;
        lv_obj_t* lblTitle = nullptr;
        lv_obj_t* pillTag = nullptr;
        lv_obj_t* lblTag = nullptr;
        lv_obj_t* cardStage = nullptr;
        lv_obj_t* spriteCanvas = nullptr;
        lv_obj_t* pipFills[5] {};
        lv_obj_t* pillMood = nullptr;
        lv_obj_t* lblMood = nullptr;
        lv_obj_t* lblSubMood = nullptr;
        lv_obj_t* btnPrimary = nullptr;
        lv_obj_t* btnSecondary = nullptr;

        lv_obj_t* statFills[5] {};
        lv_obj_t* statVals[5] {};
        lv_obj_t* lblFooter = nullptr;

        lv_task_t* taskRefresh = nullptr;
      };
    }

    template <>
    struct AppTraits<Apps::Tamagotchi> {
      static constexpr Apps app = Apps::Tamagotchi;
      static constexpr const char* icon = Screens::Symbols::heartBeat; // overridden by YoshiEggIconDesignCb in Tile.cpp

      static Screens::Screen* Create(AppControllers& controllers) {
        return new Screens::Tamagotchi(controllers.petController,
                                       controllers.dateTimeController,
                                       controllers.batteryController,
                                       controllers.settingsController,
                                       controllers.notificationManager,
                                       controllers.motorController,
                                       controllers.filesystem,
                                       controllers.lucidController,
                                       controllers.weatherController,
                                       controllers.haService,
                                       controllers.systemTask);
      }

      static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
        return true;
      }
    };
  }
}
