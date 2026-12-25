#include "displayapp/screens/settings/SettingAutoAway.h"
#include "displayapp/screens/BentoUi.h"

using namespace Pinetime::Applications::Screens;

namespace {
  void AutoAwayEventCb(lv_obj_t* obj, lv_event_t event) {
    if (event != LV_EVENT_CLICKED) {
      return;
    }
    auto* screen = static_cast<SettingAutoAway*>(lv_obj_get_user_data(obj));
    if (screen != nullptr) {
      screen->OnToggle();
    }
  }
}

SettingAutoAway::SettingAutoAway(Controllers::HomeAssistantService& haService, Controllers::MotorController& motorController)
  : haService {haService}, motorController {motorController} {
  BentoUi::SetScreenBg();

  titleLbl = BentoUi::MakeLabel(lv_scr_act(), "Auto Away", BentoUi::kGreen, &jetbrains_mono_bold_20, true);
  lv_obj_set_pos(titleLbl, 12, 8);
  lv_obj_t* tag = BentoUi::MakeLabel(lv_scr_act(), "HA", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_align(tag, lv_scr_act(), LV_ALIGN_IN_TOP_RIGHT, -12, 11);

  heroBtn = BentoUi::MakeButton(lv_scr_act(), 10, 40, 220, 96, 14, BentoUi::kGreenBg, BentoUi::kGreen, 2, this, AutoAwayEventCb);
  lv_btn_set_layout(heroBtn, LV_LAYOUT_OFF);

  lv_obj_t* cap = BentoUi::MakeLabel(heroBtn, "AUTO AWAY", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_set_pos(cap, 12, 10);

  stateLbl = BentoUi::MakeLabel(heroBtn, "ON", BentoUi::kGreen, &jetbrains_mono_bold_20, true);
  lv_obj_set_pos(stateLbl, 12, 34);

  toggleTrack = BentoUi::MakeToggle(heroBtn, 148, 28, 58, 30, &toggleKnob);
  lv_obj_set_click(toggleTrack, false);
  lv_obj_set_click(toggleKnob, false);

  statusLbl = BentoUi::MakeLabel(heroBtn, "", BentoUi::kMuted, &jetbrains_mono_14, false);
  lv_obj_set_pos(statusLbl, 12, 68);

  lv_obj_t* infoCard = BentoUi::MakeCard(lv_scr_act(), 10, 146, 220, 62, 12, BentoUi::kBarBg, BentoUi::kBorder, 1);
  infoHdrLbl = BentoUi::MakeLabel(infoCard, "When absent (60s):", BentoUi::kAmber, &jetbrains_mono_14, true);
  lv_obj_set_pos(infoHdrLbl, 10, 7);
  infoLine1Lbl = BentoUi::MakeLabel(infoCard, "", LV_COLOR_WHITE, &jetbrains_mono_14, false);
  lv_obj_set_pos(infoLine1Lbl, 10, 25);
  infoLine2Lbl = BentoUi::MakeLabel(infoCard, "", BentoUi::kGreen, &jetbrains_mono_14, false);
  lv_obj_set_pos(infoLine2Lbl, 10, 42);

  lv_obj_t* hint = BentoUi::MakeLabel(lv_scr_act(), "Also switchable from HA", BentoUi::kMuted, &jetbrains_mono_14, true);
  lv_obj_align(hint, lv_scr_act(), LV_ALIGN_IN_BOTTOM_MID, 0, -8);

  UpdateUI();
  taskRefresh = lv_task_create(RefreshTaskCallback, 250, LV_TASK_PRIO_MID, this);
}

SettingAutoAway::~SettingAutoAway() {
  if (taskRefresh != nullptr) {
    lv_task_del(taskRefresh);
  }
  lv_obj_clean(lv_scr_act());
}

void SettingAutoAway::UpdateUI() {
  lastVersion = haService.GetAutoAwayVersion();
  const bool on = haService.GetAutoAwayEnabled();
  const bool pending = haService.IsAutoAwayPendingSync();
  const auto status = haService.GetAutoAwayStatus();

  const lv_color_t accent = on ? BentoUi::kGreen : BentoUi::kCoral;
  const lv_color_t bg = on ? BentoUi::kGreenBg : BentoUi::kCoralBg;

  lv_obj_set_style_local_text_color(titleLbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, accent);
  BentoUi::StyleButton(heroBtn, bg, accent, 2, 14);
  lv_label_set_text_static(stateLbl, on ? "ON" : "OFF");
  lv_obj_set_style_local_text_color(stateLbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, accent);
  BentoUi::SetToggleState(toggleTrack, toggleKnob, on, BentoUi::kGreen);

  if (pending) {
    lv_label_set_text_static(statusLbl, "Sync on connect");
  } else if (!on) {
    lv_label_set_text_static(statusLbl, "Paused (Manual)");
  } else if (status == Controllers::HomeAssistantService::AutoAwayStatus::AwayActive) {
    lv_label_set_text_static(statusLbl, "Away: Alarm Armed");
  } else {
    lv_label_set_text_static(statusLbl, "Armed at Home");
  }
  lv_obj_set_style_local_text_color(statusLbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);

  lv_obj_set_style_local_text_color(infoHdrLbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, on ? BentoUi::kAmber : BentoUi::kMuted);
  if (on) {
    lv_label_set_text_static(infoLine1Lbl, "- Alarm ON, Lights OFF");
    lv_obj_set_style_local_text_color(infoLine1Lbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
    lv_label_set_text_static(infoLine2Lbl, "- Restore on return");
    lv_obj_set_style_local_text_color(infoLine2Lbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kGreen);
  } else {
    lv_label_set_text_static(infoLine1Lbl, "- Lights unchanged");
    lv_obj_set_style_local_text_color(infoLine1Lbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kMuted);
    lv_label_set_text_static(infoLine2Lbl, "- Tap above to re-arm");
    lv_obj_set_style_local_text_color(infoLine2Lbl, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kCoral);
  }
}

void SettingAutoAway::OnToggle() {
  haService.SetAutoAwayEnabled(!haService.GetAutoAwayEnabled(), true);
  motorController.RunUiHaptic(18);
  UpdateUI();
}

void SettingAutoAway::Refresh() {
  if (haService.GetAutoAwayVersion() != lastVersion) {
    UpdateUI();
  }
}
