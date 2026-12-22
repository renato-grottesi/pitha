#pragma once

#include <cstdint>
#include <lvgl/lvgl.h>
#include "displayapp/apps/Apps.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/Controllers.h"
#include "components/fs/FS.h"
#include "components/motor/MotorController.h"

namespace Pinetime {
  namespace Applications {
    struct TwosTile {
      bool merged = false;
      unsigned int value = 0;
    };

    namespace Screens {
      class Twos : public Screen {
      public:
        Twos(Controllers::FS& filesystem, Controllers::MotorController& motorController);
        ~Twos() override;

        void Refresh() override;
        bool OnTouchEvent(TouchEvents event) override;
        bool OnButtonPushed() override;

        lv_design_res_t OnMenuDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
        void OnMenuEvent(lv_obj_t* obj, lv_event_t event);

      private:
        enum class View : uint8_t {
          Menu = 0,
          Playing,
        };

        enum class PendingAction : uint8_t {
          None = 0,
          ShowMenu,
          ContinueGame,
          NewGame,
        };

        static constexpr int nColors = 5;
        static constexpr int nCols = 4;
        static constexpr int nRows = 4;
        static constexpr int nCells = nCols * nRows;

        Controllers::FS& filesystem;
        Controllers::MotorController& motorController;

        View view = View::Menu;
        PendingAction pendingAction = PendingAction::None;
        bool stylesInitialized = false;
        bool hasActiveGame = false;
        bool gameOver = false;
        bool saveDirty = false;

        lv_style_t cellStyles[nColors];
        lv_obj_t* menuObj = nullptr;
        lv_obj_t* scoreText = nullptr;
        lv_obj_t* gridDisplay = nullptr;
        lv_task_t* taskRefresh = nullptr;

        TwosTile grid[nRows][nCols] {};
        unsigned int displayedValues[nRows][nCols] {};
        uint32_t score = 0;
        uint32_t highScore = 0;

        void LoadSave();
        void WriteSave();
        void CleanupViews();
        void ShowMenu();
        void ShowGame(bool isNew);
        void resetGame();
        void updateScoreLabel();
        void updateGridDisplay();
        bool hasValidMove() const;
        bool tryMerge(int newRow, int newCol, int oldRow, int oldCol);
        bool tryMove(int newRow, int newCol, int oldRow, int oldCol);
        bool placeNewTile();
      };
    }

    template <>
    struct AppTraits<Apps::Twos> {
      static constexpr Apps app = Apps::Twos;
      static constexpr const char* icon = "2s";

      static Screens::Screen* Create(AppControllers& controllers) {
        return new Screens::Twos(controllers.filesystem, controllers.motorController);
      };

      static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
        return true;
      };
    };
  }
}
