#pragma once

#include <lvgl/lvgl.h>
#include <array>
#include <cstdint>
#include "displayapp/apps/Apps.h"
#include "displayapp/Controllers.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"

namespace Pinetime::Applications {
  namespace Screens {
    class Tabletop : public Screen {
    public:
      enum class ScoreMode : uint8_t {
        Up0 = 0,
        Down301 = 1,
        Down501 = 2,
      };

      struct ScoreSave {
        uint32_t magic = 0;
        uint16_t version = 0;
        uint8_t numPlayers = 4;
        uint8_t mode = 0;
        uint8_t activePlayer = 0;
        uint8_t reserved = 0;
        int16_t scores[4] {};
        uint32_t checksum = 0;
      };

      Tabletop(Controllers::MotionController& motionController,
               Controllers::MotorController& motorController,
               Controllers::Settings& settingsController,
               Controllers::FS& filesystem);
      ~Tabletop() override;

      void Refresh() override;
      bool OnButtonPushed() override;

      lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
      void OnEvent(lv_obj_t* obj, lv_event_t event);

    private:
      enum class View : uint8_t {
        Main = 0,
        Dice,
        ScoreMenu,
        ScoreSetup,
        ScoreActive,
      };

      void SetView(View v);
      void SetShakeEnabled(bool enable);
      void RollDice(bool playHaptic);
      uint32_t NextRand();

      void LoadScoreSave();
      void SaveScoreState();
      void StartNewScoreGame();

      void DrawMain(const lv_area_t* clipArea);
      void DrawDice(const lv_area_t* clipArea);
      void DrawScoreMenu(const lv_area_t* clipArea);
      void DrawScoreSetup(const lv_area_t* clipArea);
      void DrawScoreActive(const lv_area_t* clipArea);
      void HandleTap(lv_coord_t x, lv_coord_t y);

      Controllers::MotionController& motion;
      Controllers::MotorController& motor;
      Controllers::Settings& settings;
      Controllers::FS& fs;

      lv_obj_t* canvasObj = nullptr;
      lv_task_t* taskRefresh = nullptr;

      View currentView = View::Main;

      // Dice state (always starts as 1D6 on entering Dice view)
      uint8_t diceCount = 1;
      uint8_t diceSides = 6;
      uint16_t lastTotal = 0;
      uint8_t rollColorIdx = 0;
      uint8_t rollHysteresis = 0;
      bool tempShakeEnabled = false;
      uint32_t rngState = 0x5A17C3E9u;
      char breakdown[36] {};

      // Scorekeeper state (persisted in /scores.dat)
      bool hasSavedScore = false;
      uint8_t setupPlayers = 4;
      ScoreMode setupMode = ScoreMode::Down301;
      ScoreSave save {};
    };
  }

  template <>
  struct AppTraits<Apps::Tabletop> {
    static constexpr Apps app = Apps::Tabletop;
    static constexpr const char* icon = Screens::Symbols::dice;

    static Screens::Screen* Create(AppControllers& controllers) {
      return new Screens::Tabletop(controllers.motionController,
                                   controllers.motorController,
                                   controllers.settingsController,
                                   controllers.filesystem);
    }

    static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
      return true;
    }
  };
}
