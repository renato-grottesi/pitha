#pragma once

#include "displayapp/apps/Apps.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/Controllers.h"
#include "displayapp/screens/Symbols.h"
#include "components/breathe/BreatheController.h"
#include "components/motor/MotorController.h"
#include "utility/DirtyValue.h"
#include <lvgl/lvgl.h>
#include <array>
#include <cstdint>

namespace Pinetime::Applications {
  namespace Screens {
    class Breathe : public Screen {
    public:
      Breathe(Controllers::BreatheController& breatheController, Controllers::MotorController& motorController);
      ~Breathe() override;

      void Refresh() override;
      bool OnTouchEvent(TouchEvents event) override;
      bool OnButtonPushed() override;
      void OnDisplaySleep() override;
      void OnDisplayWake() override;

      void OnButtonEvent(lv_obj_t* obj, lv_event_t event);

    private:
      enum class UiView : uint8_t {
        SelectMode = 0,
        SelectDuration,
        Running,
        Summary,
        Stats,
      };

      void ClearWidgetPointers();
      void BuildView(UiView view);
      void BuildModeSelect();
      void BuildDurationSelect();
      void BuildRunning();
      void BuildSummary();
      void BuildStats();
      void UpdateRunningHud(TickType_t nowTick, bool force);
      void InvalidateCircleDelta(float prevR, float currR);
      void DrawCircle(lv_obj_t* obj, const lv_area_t* clipArea);

      static lv_design_res_t CircleDesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode);

      Controllers::BreatheController& breathe;
      Controllers::MotorController& motorController;

      UiView currentView = UiView::SelectMode;
      UiView pendingView = UiView::SelectMode;
      bool uiRebuildPending = false;
      Controllers::BreatheController::Mode selectedMode = Controllers::BreatheController::Mode::Resonance;

      // Active view LVGL object handles (only current view's objects exist at once)
      lv_obj_t* lblTitle = nullptr;
      std::array<lv_obj_t*, 4> btnGrid {};
      lv_obj_t* canvasObj = nullptr;
      lv_obj_t* lblTimer = nullptr;
      lv_obj_t* lblHr = nullptr;
      lv_obj_t* lblSync = nullptr;
      lv_obj_t* lblPhase = nullptr;
      lv_obj_t* btnStop = nullptr;
      lv_obj_t* btnDone = nullptr;
      lv_obj_t* btnStats = nullptr;

      lv_task_t* taskRefresh = nullptr;

      // Dirty-region circle animation state
      float currentRadius = 24.0f;
      float lastDrawnRadius = 24.0f;
      bool hasPrevRadius = false;
      bool isSleeping = false;

      // DirtyValue guards for minimal HUD invalidation
      Utility::DirtyValue<uint32_t> displayedSeconds;
      Utility::DirtyValue<uint8_t> displayedHr;
      Utility::DirtyValue<int8_t> displayedSync;
      Utility::DirtyValue<Controllers::BreatheController::Phase> displayedPhase;
    };
  }

  template <>
  struct AppTraits<Apps::Breathe> {
    static constexpr Apps app = Apps::Breathe;
    static constexpr const char* icon = Screens::Symbols::spa;

    static Screens::Screen* Create(AppControllers& controllers) {
      return new Screens::Breathe(controllers.breatheController, controllers.motorController);
    }

    static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
      return true;
    }
  };
}
