#pragma once

#include <lvgl/lvgl.h>
#include <array>
#include <cstdint>
#include "components/lucid/LucidController.h"
#include "displayapp/apps/Apps.h"
#include "displayapp/Controllers.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"

namespace Pinetime::Applications {
  namespace Screens {
    class Lucid : public Screen {
    public:
      Lucid(DisplayApp* app, Controllers::LucidController& lucidController, Controllers::MotorController& motorController);
      ~Lucid() override;

      void Refresh() override;
      bool OnButtonPushed() override;

      lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
      void OnEvent(lv_obj_t* obj, lv_event_t event);

      void SyncFromPrompt();

    private:
      enum class View : uint8_t {
        Main = 0,
        Checks,
        RealityCheck,
        AwakeCheck,
        MorningSummary,
        Conditions,
        Log,
      };

      void SetView(View v);
      void LoadLogEntries();

      void DrawMain(const lv_area_t* clipArea);
      void DrawChecks(const lv_area_t* clipArea);
      void DrawRealityCheck(const lv_area_t* clipArea);
      void DrawAwakeCheck(const lv_area_t* clipArea);
      void DrawMorningSummary(const lv_area_t* clipArea);
      void DrawConditions(const lv_area_t* clipArea);
      void DrawLog(const lv_area_t* clipArea);

      void HandleTap(lv_coord_t x, lv_coord_t y);

      DisplayApp* app;
      Controllers::LucidController& lucid;
      Controllers::MotorController& motor;

      lv_obj_t* canvasObj = nullptr;
      lv_task_t* taskRefresh = nullptr;

      View currentView = View::Main;
      bool lastSleeping = false;
      uint16_t lastSleepMin = 0;
      uint8_t selectedConditions = 0;

      std::array<Controllers::LucidController::NightRecord, 5> recentNights {};
      std::array<int8_t, 5> recentDvPct {};
      uint8_t recentCount = 0;
    };
  }

  template <>
  struct AppTraits<Apps::Lucid> {
    static constexpr Apps app = Apps::Lucid;
    static constexpr const char* icon = Screens::Symbols::moon;

    static Screens::Screen* Create(AppControllers& controllers) {
      return new Screens::Lucid(controllers.displayApp, *controllers.lucidController, controllers.motorController);
    }

    static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
      return true;
    }
  };
}
