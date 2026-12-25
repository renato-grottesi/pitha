#pragma once

#include <array>
#include <cstdint>
#include <lvgl/lvgl.h>
#include "components/fs/FS.h"
#include "components/motion/MotionController.h"
#include "components/motor/MotorController.h"
#include "displayapp/Controllers.h"
#include "displayapp/apps/Apps.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"
#include "systemtask/SystemTask.h"
#include "systemtask/WakeLock.h"

namespace Pinetime::Applications::Screens {
  class PacRing : public Screen {
  public:
    PacRing(Controllers::MotionController& motionController,
            Controllers::MotorController& motorController,
            System::SystemTask& systemTask,
            Controllers::FS& filesystem);
    ~PacRing() override;

    void Refresh() override;
    bool OnButtonPushed() override;
    lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
    void OnEvent(lv_obj_t* obj, lv_event_t event);

  private:
    enum class Mode : uint8_t {
      Menu = 0,
      Playing,
      Paused,
      LevelClear,
      Respawn,
      GameOver,
    };

    struct Actor {
      uint8_t ring = 0;         // 0=outer, 1=mid, 2=inner
      uint8_t targetRing = 0;   // == ring when not sliding through a radial gate
      uint8_t gateSlot = 0;     // 0..23
      int16_t angQ4 = 0;        // 0..383 (24 slots * 16 substeps)
      int8_t dir = 1;           // +1 CW, -1 CCW
      int8_t headingDeg = 0;    // visual heading quantized (ang96 index 0..95)
      uint8_t radialPct = 0;    // 0..100 while transitioning ring -> targetRing
      uint8_t prevRing = 0;
      int16_t prevX = 120;
      int16_t prevY = 120;
      uint8_t respawnTicks = 0; // ghosts only: >0 while eaten
      uint8_t moveAccum = 0;
    };

    void LoadSave();
    void SaveHighScore();
    void StartGame();
    void SetupLevel(uint8_t lvl);
    void ResetPositions();
    void RecalibrateTilt();
    void SetMode(Mode m);

    void StepPlaying();
    void StepPac();
    void StepGhost(uint8_t idx);
    void CheckCollisions();
    void InvalidateCircle(int16_t cx, int16_t cy, int16_t r);
    void InvalidateHub();
    void GetActorXY(const Actor& a, int16_t& x, int16_t& y) const;
    void DrawMaze(const lv_area_t* clipArea) const;
    void DrawDots(const lv_area_t* clipArea) const;
    void DrawHub(const lv_area_t* clipArea) const;
    void DrawPac(const lv_area_t* clipArea) const;
    void DrawGhost(const lv_area_t* clipArea, const Actor& g, uint8_t idx) const;
    void DrawOverlay(const lv_area_t* clipArea) const;

    Controllers::MotionController& motionController;
    Controllers::MotorController& motorController;
    System::WakeLock wakeLock;
    Controllers::FS& filesystem;

    Mode mode = Mode::Menu;
    bool wakeLocked = false;
    uint8_t level = 1;
    uint8_t bestLevel = 1;
    uint8_t lives = 3;
    uint8_t dotsLeft = 48;
    uint8_t ghostsEatenCombo = 0;
    uint16_t powerTicks = 0;
    uint16_t powerMaxTicks = 160;
    uint16_t stateTicks = 0;
    uint16_t animTicks = 0;
    uint16_t popupTicks = 0;
    int16_t popupX = 120;
    int16_t popupY = 120;
    uint16_t popupVal = 200;
    uint32_t score = 0;
    uint32_t highScore = 0;

    int32_t zeroX = 0;
    int32_t zeroY = 0;
    int32_t filtX = 0;
    int32_t filtY = 0;

    // 48 collectible slots: 0..23 outer, 24..35 mid (even), 36..47 inner (even)
    uint64_t dotsMask = 0;
    Actor pac {};
    std::array<Actor, 2> ghosts {};

    lv_obj_t* canvasObj = nullptr;
    lv_task_t* taskRefresh = nullptr;
  };
}

namespace Pinetime::Applications {
  template <>
  struct AppTraits<Apps::PacRing> {
    static constexpr Apps app = Apps::PacRing;
    static constexpr const char* icon = Screens::Symbols::crosshairs;

    static Screens::Screen* Create(AppControllers& controllers) {
      return new Screens::PacRing(controllers.motionController,
                                  controllers.motorController,
                                  *controllers.systemTask,
                                  controllers.filesystem);
    }

    static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
      return true;
    }
  };
}
