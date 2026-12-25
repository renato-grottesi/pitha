#include "displayapp/screens/HomeAssistantSwitches.h"
#include <cstring>
#include "displayapp/screens/BentoUi.h"
#include "displayapp/screens/Symbols.h"

using namespace Pinetime::Applications::Screens;

namespace {
  void SwitchEventCallback(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<HomeAssistantSwitches*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }
}

HomeAssistantSwitches::HomeAssistantSwitches(Controllers::HomeAssistantService& haService,
                                             Controllers::MotorController& motorController)
  : haService {haService}, motorController {motorController} {

  haService.NotifyScreenOpen(2);
  lastSeenVersion = haService.GetSwitchesVersion();
  BentoUi::SetScreenBg();

  for (uint8_t i = 0; i < Controllers::HomeAssistantService::NumSwitches; ++i) {
    const uint8_t col = i % 2;
    const uint8_t row = i / 2;

    lv_obj_t* btn = BentoUi::MakeButton(lv_scr_act(),
                                        static_cast<lv_coord_t>(4 + col * 120),
                                        static_cast<lv_coord_t>(4 + row * 78),
                                        112,
                                        72,
                                        12,
                                        BentoUi::kSurface,
                                        BentoUi::kBorder,
                                        1,
                                        this,
                                        SwitchEventCallback);

    lv_obj_t* lbl = BentoUi::MakeLabel(btn, "", BentoUi::kMuted, nullptr, false);
    lv_label_set_align(lbl, LV_LABEL_ALIGN_CENTER);
    lv_obj_align(lbl, btn, LV_ALIGN_CENTER, 0, 0);

    switchBtns[i] = btn;
    switchLabels[i] = lbl;
  }

  UpdateButtons();
  taskRefresh = lv_task_create(RefreshTaskCallback, 50, LV_TASK_PRIO_MID, this);
}

HomeAssistantSwitches::~HomeAssistantSwitches() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void HomeAssistantSwitches::UpdateButtons() {
  uint8_t visIdx = 0;
  for (uint8_t i = 0; i < Controllers::HomeAssistantService::NumSwitches; ++i) {
    const auto& sw = haService.GetSwitch(i);
    const bool hidden = Controllers::HomeAssistantService::IsSlotHidden(sw.name);
    lv_obj_set_hidden(switchBtns[i], hidden);
    if (!hidden) {
      const uint8_t col = visIdx % 2;
      const uint8_t row = visIdx / 2;
      lv_obj_set_pos(switchBtns[i], static_cast<lv_coord_t>(4 + col * 120), static_cast<lv_coord_t>(4 + row * 78));
      ++visIdx;
    }

    auto& cache = switchCache[i];
    if (cache.initialized && cache.state == sw.state && std::strcmp(cache.name, sw.name) == 0) {
      continue;
    }

    if (!hidden) {
      const bool needsStyle = !cache.initialized || Controllers::HomeAssistantService::IsSlotHidden(cache.name);
      if (needsStyle || cache.state != sw.state) {
        const lv_color_t bgCol = sw.state ? BentoUi::kGreenBg : BentoUi::kSurface;
        const lv_color_t bdCol = sw.state ? BentoUi::kGreen : BentoUi::kBorder;
        const lv_color_t txtCol = sw.state ? BentoUi::kGreen : BentoUi::kMuted;
        BentoUi::StyleButton(switchBtns[i], bgCol, bdCol, 1, 12);
        lv_obj_set_style_local_text_color(switchLabels[i], LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, txtCol);
      }

      lv_label_set_text_fmt(switchLabels[i], "%s\n%s %s", sw.name, Symbols::toggleOn, sw.state ? "ON" : "OFF");
      lv_obj_align(switchLabels[i], switchBtns[i], LV_ALIGN_CENTER, 0, 0);
    }

    std::strncpy(cache.name, sw.name, sizeof(cache.name) - 1);
    cache.name[sizeof(cache.name) - 1] = '\0';
    cache.state = sw.state;
    cache.initialized = true;
  }
}

void HomeAssistantSwitches::OnEvent(lv_obj_t* obj, lv_event_t event) {
  if (event == LV_EVENT_CLICKED) {
    for (uint8_t i = 0; i < Controllers::HomeAssistantService::NumSwitches; ++i) {
      if (obj == switchBtns[i]) {
        haService.ToggleSwitch(i);
        motorController.RunUiHaptic(15);
        lastSeenVersion = haService.GetSwitchesVersion();
        UpdateButtons();
        return;
      }
    }
  }
}

void HomeAssistantSwitches::Refresh() {
  const uint32_t ver = haService.GetSwitchesVersion();
  if (ver != lastSeenVersion) {
    lastSeenVersion = ver;
    UpdateButtons();
  }
}
