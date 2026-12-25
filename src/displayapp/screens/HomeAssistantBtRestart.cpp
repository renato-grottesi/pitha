#include "displayapp/screens/HomeAssistantBtRestart.h"
#include <FreeRTOS.h>
#include <task.h>
#include "displayapp/screens/BentoUi.h"
#include "displayapp/screens/Symbols.h"

using namespace Pinetime::Applications::Screens;

namespace {
  void BtRestartBtnCallback(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<HomeAssistantBtRestart*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnButtonEvent(obj, event);
    }
  }
}

HomeAssistantBtRestart::HomeAssistantBtRestart(Controllers::HomeAssistantService& haService,
                                               Controllers::MotorController& motorController)
  : haService {haService}, motorController {motorController} {

  BentoUi::SetScreenBg();

  titleLabel = BentoUi::MakeLabel(lv_scr_act(), "", BentoUi::kCyan, &jetbrains_mono_bold_20, false);
  lv_label_set_text_fmt(titleLabel, "%s Bluetooth", Symbols::bluetooth);
  lv_obj_align(titleLabel, nullptr, LV_ALIGN_IN_TOP_MID, 0, 14);

  lv_obj_t* card = BentoUi::MakeCard(lv_scr_act(), 10, 56, 220, 96, 14, BentoUi::kBarBg, BentoUi::kBorder, 1);

  statusLabel = BentoUi::MakeLabel(card, "", BentoUi::kAmber, &jetbrains_mono_14, false);
  lv_label_set_align(statusLabel, LV_LABEL_ALIGN_CENTER);
  lv_obj_align(statusLabel, card, LV_ALIGN_CENTER, 0, 0);

  restartBtn = BentoUi::MakeButton(lv_scr_act(), 12, 172, 216, 56, 12, BentoUi::kCyanBg, BentoUi::kCyan, 1, this, BtRestartBtnCallback);

  lv_obj_t* btnLbl = BentoUi::MakeLabel(restartBtn, "", BentoUi::kCyan, &jetbrains_mono_bold_20, false);
  lv_label_set_text_fmt(btnLbl, "%s Restart BT", Symbols::bluetooth);
  lv_obj_align(btnLbl, restartBtn, LV_ALIGN_CENTER, 0, 0);

  TriggerRestart();

  taskRefresh = lv_task_create(RefreshTaskCallback, 250, LV_TASK_PRIO_MID, this);
}

HomeAssistantBtRestart::~HomeAssistantBtRestart() {
  if (taskRefresh != nullptr) {
    lv_task_del(taskRefresh);
  }
  lv_obj_clean(lv_scr_act());
}

void HomeAssistantBtRestart::TriggerRestart() {
  restartTick = xTaskGetTickCount();
  haService.RestartBluetooth();
  motorController.RunForDuration(30);
  UpdateStatusUI();
}

void HomeAssistantBtRestart::UpdateStatusUI() {
  const uint32_t elapsedMs = ((xTaskGetTickCount() - restartTick) * 1000) / configTICK_RATE_HZ;
  BtStatus status = BtStatus::Advertising;
  if (elapsedMs < 1200) {
    status = BtStatus::Restarting;
  } else if (haService.IsBleConnected()) {
    status = BtStatus::Connected;
  }

  if (status == lastStatus) {
    return;
  }
  lastStatus = status;

  if (status == BtStatus::Restarting) {
    lv_obj_set_style_local_text_color(statusLabel, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kAmber);
    lv_label_set_text_static(statusLabel, "Restarting BT\nDropping link");
  } else if (status == BtStatus::Connected) {
    lv_obj_set_style_local_text_color(statusLabel, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kGreen);
    lv_label_set_text_static(statusLabel, "Connected!\nHA Active");
  } else {
    lv_obj_set_style_local_text_color(statusLabel, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kCyan);
    lv_label_set_text_static(statusLabel, "Fast Advertising\nWaiting for HA");
  }
  lv_obj_align(statusLabel, lv_obj_get_parent(statusLabel), LV_ALIGN_CENTER, 0, 0);
}

void HomeAssistantBtRestart::Refresh() {
  UpdateStatusUI();
}

void HomeAssistantBtRestart::OnButtonEvent(lv_obj_t* obj, lv_event_t event) {
  if (obj == restartBtn && event == LV_EVENT_CLICKED) {
    TriggerRestart();
  }
}
