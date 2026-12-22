#pragma once

#include <array>
#include <cstdint>
#include <FreeRTOS.h>
#include <task.h>
#include <lvgl/lvgl.h>
#include "displayapp/apps/Apps.h"
#include "displayapp/Controllers.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"
#include "components/fs/FS.h"
#include "components/motor/MotorController.h"

namespace Pinetime {
  namespace Applications {
    namespace Screens {
      class Yahtzee : public Screen {
      public:
        static constexpr uint8_t NumDice = 5;
        static constexpr uint8_t NumCategories = 13;
        static constexpr uint8_t NumUpper = 6;
        static constexpr uint8_t NumRounds = 13;
        static constexpr uint8_t MaxRolls = 3;

        enum class AiLevel : uint8_t {
          Easy = 0,
          Med = 1,
          Hard = 2,
        };

        enum class Page : uint8_t {
          Menu = 0,
          Dice,
          Upper,
          Lower,
          GameOver,
        };

        Yahtzee(Controllers::FS& filesystem, Controllers::MotorController& motorController);
        ~Yahtzee() override;

        void Refresh() override;
        bool OnTouchEvent(TouchEvents event) override;
        bool OnButtonPushed() override;

        lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
        void OnEvent(lv_obj_t* obj, lv_event_t event);

        // Exposed for deterministic headless unit testing.
        static uint8_t ScoreCategory(const uint8_t dice[NumDice], uint8_t category, const int8_t playerScores[NumCategories]);
        static bool IsYahtzee(const uint8_t dice[NumDice]);
        static uint8_t ChooseAiHoldMask(const uint8_t dice[NumDice],
                                        uint8_t rollsLeft,
                                        const int8_t aiScores[NumCategories],
                                        const int8_t oppScores[NumCategories],
                                        AiLevel level,
                                        uint32_t& rng);
        static uint8_t ChooseAiCategory(const uint8_t dice[NumDice],
                                        const int8_t aiScores[NumCategories],
                                        const int8_t oppScores[NumCategories],
                                        AiLevel level);

      private:
        enum class AiPhase : uint8_t {
          Idle = 0,
          Rolling,
          Holding,
          ScoredBanner,
        };

        struct SaveData {
          uint32_t magic;
          uint8_t version;
          uint8_t hasActiveGame;
          uint8_t aiLevel;
          uint8_t round;
          uint8_t turn;
          uint8_t rollsLeft;
          uint8_t hasRolled;
          uint8_t dice[NumDice];
          uint8_t locked[NumDice];
          int8_t scores[2][NumCategories];
          uint8_t yahtzeeBonus[2];
          uint16_t highScore[3];
          uint32_t checksum;
        };

        void LoadSave();
        void WriteSave();
        void StartNewGame();
        void RollUnlockedDice();
        void CommitScore(uint8_t player, uint8_t category);
        void StartAiTurn();
        void StepAiTurn(TickType_t now);
        void FinishGame();

        uint16_t UpperSum(uint8_t player) const;
        uint16_t UpperBonus(uint8_t player) const;
        uint16_t LowerSum(uint8_t player) const;
        uint16_t GrandTotal(uint8_t player) const;
        void UpdateHandSummary();

        void SetPage(Page page);
        void SetStatusMsg(const char* msg, uint32_t durationMs);
        void PlayHaptic(uint8_t ms);
        uint32_t NextRand();

        void DrawMenu(const lv_area_t* clipArea);
        void DrawDice(const lv_area_t* clipArea);
        void DrawScorePage(const lv_area_t* clipArea, bool upper);
        void DrawGameOver(const lv_area_t* clipArea);

        void HandleMenuTap(lv_coord_t x, lv_coord_t y);
        void HandleDiceTap(lv_coord_t x, lv_coord_t y);
        void HandleScoreTap(lv_coord_t x, lv_coord_t y, bool upper);
        void HandleGameOverTap(lv_coord_t x, lv_coord_t y);

        Controllers::FS& filesystem;
        Controllers::MotorController& motorController;

        lv_obj_t* canvasObj = nullptr;
        lv_task_t* taskRefresh = nullptr;

        Page currentPage = Page::Menu;
        AiLevel aiLevel = AiLevel::Med;
        bool hasActiveGame = false;
        bool saveDirty = false;
        bool swipeCancelledTap = false;

        uint8_t round = 0;      // 0..12
        uint8_t turn = 0;       // 0=YOU, 1=AI
        uint8_t rollsLeft = MaxRolls;
        bool hasRolled = false;

        uint8_t dice[NumDice] {1, 2, 3, 4, 5};
        uint8_t animDice[NumDice] {1, 2, 3, 4, 5};
        bool locked[NumDice] {};
        int8_t scores[2][NumCategories] {};
        uint8_t yahtzeeBonus[2] {};
        uint16_t highScore[3] {};

        int8_t armedCategory = -1;
        bool rollAnimating = false;
        uint8_t rollAnimFrames = 0;
        TickType_t rollAnimTick = 0;

        AiPhase aiPhase = AiPhase::Idle;
        TickType_t aiNextTick = 0;
        uint8_t aiHoldMask = 0;

        char statusBuf[28] {};
        TickType_t statusUntilTick = 0;
        bool hasTempStatus = false;

        uint32_t rngState = 0x5A17C0DEu;
      };
    }

    template <>
    struct AppTraits<Apps::Yahtzee> {
      static constexpr Apps app = Apps::Yahtzee;
      static constexpr const char* icon = Screens::Symbols::threeDice;

      static Screens::Screen* Create(AppControllers& controllers) {
        return new Screens::Yahtzee(controllers.filesystem, controllers.motorController);
      }

      static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
        return true;
      }
    };
  }
}
