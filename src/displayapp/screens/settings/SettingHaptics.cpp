#include "displayapp/screens/settings/SettingHaptics.h"

#include <array>
#include <lvgl/lvgl.h>
#include "displayapp/screens/Symbols.h"

using namespace Pinetime::Applications::Screens;

namespace {
  struct Option {
    bool enabled;
    const char* name;
  };

  constexpr std::array<Option, 2> options = {{
    {true, "On"},
    {false, "Off"},
  }};

  std::array<CheckboxList::Item, CheckboxList::MaxItems> CreateOptionArray() {
    std::array<CheckboxList::Item, CheckboxList::MaxItems> optionArray {};
    for (size_t i = 0; i < CheckboxList::MaxItems; ++i) {
      if (i < options.size()) {
        optionArray[i].name = options[i].name;
        optionArray[i].enabled = true;
      } else {
        optionArray[i].name = "";
        optionArray[i].enabled = false;
      }
    }
    return optionArray;
  }

  uint32_t GetDefaultOption(bool currentEnabled) {
    return currentEnabled ? 0U : 1U;
  }
}

SettingHaptics::SettingHaptics(Controllers::Settings& settingsController, Controllers::MotorController& motorController)
  : checkboxList(
      0,
      1,
      "UI Haptics",
      Symbols::bell,
      GetDefaultOption(settingsController.GetUiHapticsEnabled()),
      [&settings = settingsController, &motor = motorController](uint32_t index) {
        if (index >= options.size()) {
          return;
        }
        const bool enabled = options[index].enabled;
        settings.SetUiHapticsEnabled(enabled);
        settings.SaveSettings();
        motor.SetUiHapticsEnabled(enabled);
        if (enabled) {
          motor.RunUiHaptic(22);
        }
      },
      CreateOptionArray()) {
}

SettingHaptics::~SettingHaptics() {
  lv_obj_clean(lv_scr_act());
}
