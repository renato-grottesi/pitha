#pragma once

#include <array>
#include <cstdint>
#include <lvgl/lvgl.h>
#include "components/fs/FS.h"
#include "components/motor/MotorController.h"
#include "displayapp/Controllers.h"
#include "displayapp/apps/Apps.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"
#include "systemtask/SystemTask.h"
#include "systemtask/WakeLock.h"

namespace Pinetime::Applications::Screens {
  class Dino : public Screen {
  public:
    Dino(Controllers::MotorController& motorController, System::SystemTask& systemTask, Controllers::FS& filesystem);
    ~Dino() override;

    void Refresh() override;
    bool OnButtonPushed() override;
    bool OnTouchEvent(TouchEvents event) override;
    bool OnTouchEvent(uint16_t x, uint16_t y) override;
    lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
    void OnEvent(lv_obj_t* obj, lv_event_t event);

  private:
    enum class Mode : uint8_t { Ready = 0, Playing, GameOver };
    enum class ObsType : uint8_t { None = 0, SmallCactus, TallCactus, DoubleCactus, BirdLow, BirdHigh };

    struct Obstacle {
      ObsType type = ObsType::None;
      int16_t x = 0;
      int16_t prevX = 0;
      int16_t y = 0;
      int16_t w = 0;
      int16_t h = 0;
    };

    struct Cloud {
      int16_t x = 0;
      int16_t prevX = 0;
      int16_t y = 0;
    };

    void LoadSave();
    void SaveHighScore();
    void StartRun();
    void ResetRun();
    void SetMode(Mode m);
    void AddObstacle(ObsType type, int16_t x, int16_t yOffsetFromGround = 0);
    void SpawnNextWave(int16_t startX);
    uint32_t NextRand();
    void StepPhysics();
    bool CheckHit(const Obstacle& o) const;
    void InvalidateBox(int16_t x, int16_t y, int16_t w, int16_t h);
    void DrawDino(const lv_area_t* clipArea) const;
    void DrawObstacle(const Obstacle& o, const lv_area_t* clipArea) const;

    Controllers::MotorController& motorController;
    System::WakeLock wakeLock;
    Controllers::FS& filesystem;

    Mode mode = Mode::Ready;
    bool wakeLocked = false;
    bool jumpHeld = false;
    bool duckHeld = false;
    bool jumpJustStarted = false;
    bool isDucking = false;
    bool onGround = true;
    uint8_t jumpHoldTicks = 0;
    uint8_t swipeDuckTicks = 0;
    uint8_t debounceTicks = 0;
    uint8_t flashTicks = 0;
    uint16_t animTicks = 0;
    uint16_t lastMilestone = 0;
    uint32_t rng = 0xD1A01234U;
    uint32_t score = 0;
    uint32_t scoreAccum = 0;
    uint32_t highScore = 0;

    int16_t dinoYQ4 = 0;
    int16_t dinoVyQ4 = 0;
    int16_t prevDinoY = 0;
    int16_t prevDinoW = 24;
    int16_t prevDinoH = 28;
    bool prevDucking = false;

    uint16_t groundScroll = 0;
    uint16_t waveCount = 0;
    int16_t nextWaveGap = 160;
    std::array<Obstacle, 4> obstacles {};
    std::array<Cloud, 2> clouds {};

    lv_obj_t* canvasObj = nullptr;
    lv_task_t* taskRefresh = nullptr;
  };
}

namespace Pinetime::Applications {
  template <>
  struct AppTraits<Apps::Dino> {
    static constexpr Apps app = Apps::Dino;
    static constexpr const char* icon = Screens::Symbols::gamepad;

    static Screens::Screen* Create(AppControllers& controllers) {
      return new Screens::Dino(controllers.motorController, *controllers.systemTask, controllers.filesystem);
    }

    static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
      return true;
    }
  };
}
