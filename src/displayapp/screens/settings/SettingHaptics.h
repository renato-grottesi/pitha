#pragma once

#include <lvgl/lvgl.h>

#include "components/motor/MotorController.h"
#include "components/settings/Settings.h"
#include "displayapp/screens/CheckboxList.h"
#include "displayapp/screens/Screen.h"

namespace Pinetime {
  namespace Applications {
    namespace Screens {

      class SettingHaptics : public Screen {
      public:
        SettingHaptics(Controllers::Settings& settingsController, Controllers::MotorController& motorController);
        ~SettingHaptics() override;

      private:
        CheckboxList checkboxList;
      };
    }
  }
}
