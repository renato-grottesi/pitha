#pragma once

#include <memory>
#include "components/brightness/BrightnessController.h"
#include "components/motor/MotorController.h"
#include "components/settings/Settings.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/ScreenList.h"

namespace Pinetime::Applications {
  class DisplayApp;
}

namespace Pinetime::Applications::Screens {
  class SettingDisplay : public Screen {
  public:
    SettingDisplay(DisplayApp* app,
                   Controllers::Settings& settingsController,
                   Controllers::BrightnessController& brightnessController,
                   Controllers::MotorController& motorController);
    ~SettingDisplay() override;

    bool OnTouchEvent(TouchEvents event) override;

  private:
    std::unique_ptr<Screen> CreateScreen(unsigned int screenNum);

    DisplayApp* app;
    Controllers::Settings& settingsController;
    Controllers::BrightnessController& brightnessController;
    Controllers::MotorController& motorController;
    ScreenList<2> screens;
  };
}
