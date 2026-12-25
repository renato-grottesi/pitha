#include "displayapp/screens/settings/SettingBluetooth.h"
#include <FreeRTOS.h>
#include <task.h>
#include "displayapp/DisplayApp.h"
#include "displayapp/Messages.h"
#include "displayapp/screens/BentoUi.h"
#include "displayapp/screens/Symbols.h"

using namespace Pinetime::Applications::Screens;

namespace {
  void BtEventCb(lv_obj_t* obj, lv_event_t event) {
    if (event != LV_EVENT_CLICKED) {
      return;
    }
    auto* screen = static_cast<SettingBluetooth*>(lv_obj_get_user_data(obj));
    if (screen != nullptr) {
      screen->OnButtonEvent(obj);
    }
  }
}

SettingBluetooth::SettingBluetooth(DisplayApp* app,
                                   Controllers::Settings& settingsController,
                                   Controllers::HomeAssistantService& haService,
                                   Controllers::MotorController& motorController)
  : app {app}, settings {settingsController}, haService {haService}, motorController {motorController} {
  BentoUi::SetScreenBg();
  BentoUi::MakeHeader("Bluetooth", BentoUi::kCyan);

  statusCard = BentoUi::MakeCard(lv_scr_act(), 10, 38, 220, 64, 13, BentoUi::kBarBg, BentoUi::kBorder, 1);
  statusDot = BentoUi::MakeDot(statusCard, 14, 26, 12, true, BentoUi::kCyan);
  statusTitle = BentoUi::MakeLabel(statusCard, "", BentoUi::kCyan, &jetbrains_mono_bold_20, false);
  lv_obj_set_pos(statusTitle, 36, 11);
  statusSub = BentoUi::MakeLabel(statusCard, "", BentoUi::kMuted, &jetbrains_mono_14, false);
  lv_obj_set_pos(statusSub, 36, 37);

  lv_obj_t* radioLbl = BentoUi::MakeLabel(lv_scr_act(), "RADIO", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_set_pos(radioLbl, 12, 110);

  btnEnable = BentoUi::MakeButton(lv_scr_act(), 10, 128, 106, 44, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, BtEventCb);
  lblEnable = BentoUi::MakeLabel(btnEnable, "Enabled", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_align(lblEnable, btnEnable, LV_ALIGN_CENTER, 0, 0);

  btnDisable = BentoUi::MakeButton(lv_scr_act(), 124, 128, 106, 44, 10, BentoUi::kSurface, BentoUi::kBorder, 1, this, BtEventCb);
  lblDisable = BentoUi::MakeLabel(btnDisable, "Disabled", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_align(lblDisable, btnDisable, LV_ALIGN_CENTER, 0, 0);

  btnRestart = BentoUi::MakeButton(lv_scr_act(), 10, 182, 220, 48, 12, BentoUi::kCyanBg, BentoUi::kCyan, 1, this, BtEventCb);
  lv_obj_t* rstLbl = BentoUi::MakeLabel(btnRestart, "", BentoUi::kCyan, &jetbrains_mono_bold_20, false);
  lv_label_set_text_fmt(rstLbl, "%s Restart BT", Symbols::bluetooth);
  lv_obj_align(rstLbl, btnRestart, LV_ALIGN_CENTER, 0, 0);

  lastRadioEnabled = !settings.GetBleRadioEnabled(); // force initial style refresh
  UpdateUI();
  taskRefresh = lv_task_create(RefreshTaskCallback, 250, LV_TASK_PRIO_MID, this);
}

SettingBluetooth::~SettingBluetooth() {
  if (taskRefresh != nullptr) {
    lv_task_del(taskRefresh);
  }
  lv_obj_clean(lv_scr_act());
}

void SettingBluetooth::UpdateUI() {
  const bool radioEnabled = settings.GetBleRadioEnabled();
  if (radioEnabled != lastRadioEnabled) {
    lastRadioEnabled = radioEnabled;
    BentoUi::SetPillState(btnEnable, lblEnable, radioEnabled, BentoUi::kGreen, BentoUi::kGreenBg);
    BentoUi::SetPillState(btnDisable, lblDisable, !radioEnabled, BentoUi::kCoral, BentoUi::kCoralBg);
  }

  LinkStatus status = LinkStatus::Advertising;
  if (!radioEnabled) {
    status = LinkStatus::Disabled;
    restartPending = false;
  } else if (restartPending) {
    const uint32_t elapsedMs = ((xTaskGetTickCount() - restartTick) * 1000) / configTICK_RATE_HZ;
    if (elapsedMs < 1200) {
      status = LinkStatus::Restarting;
    } else {
      restartPending = false;
      status = haService.IsBleConnected() ? LinkStatus::Connected : LinkStatus::Advertising;
    }
  } else if (haService.IsBleConnected()) {
    status = LinkStatus::Connected;
  }

  if (status == lastStatus) {
    return;
  }
  lastStatus = status;

  lv_color_t accent = BentoUi::kCyan;
  const char* title = "Fast Adv";
  const char* sub = "Waiting for HA";
  if (status == LinkStatus::Disabled) {
    accent = BentoUi::kCoral;
    title = "Disabled";
    sub = "Radio Off";
  } else if (status == LinkStatus::Restarting) {
    accent = BentoUi::kAmber;
    title = "Restarting";
    sub = "Dropping link";
  } else if (status == LinkStatus::Connected) {
    accent = BentoUi::kGreen;
    title = "Connected";
    sub = "HA Active";
  }

  BentoUi::StyleCard(statusCard, BentoUi::kBarBg, accent, 1, 13);
  BentoUi::StyleCard(statusDot, accent, accent, 0, 6);
  lv_label_set_text_static(statusTitle, title);
  lv_obj_set_style_local_text_color(statusTitle, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, accent);
  lv_label_set_text_static(statusSub, sub);
}

void SettingBluetooth::OnButtonEvent(lv_obj_t* obj) {
  const bool cur = settings.GetBleRadioEnabled();
  if (obj == btnEnable && !cur) {
    settings.SetBleRadioEnabled(true);
    app->PushMessage(Display::Messages::BleRadioEnableToggle);
    motorController.RunUiHaptic(14);
    UpdateUI();
  } else if (obj == btnDisable && cur) {
    settings.SetBleRadioEnabled(false);
    app->PushMessage(Display::Messages::BleRadioEnableToggle);
    motorController.RunUiHaptic(14);
    UpdateUI();
  } else if (obj == btnRestart && cur) {
    restartTick = xTaskGetTickCount();
    restartPending = true;
    haService.RestartBluetooth();
    motorController.RunUiHaptic(30);
    UpdateUI();
  }
}

void SettingBluetooth::Refresh() {
  UpdateUI();
}
