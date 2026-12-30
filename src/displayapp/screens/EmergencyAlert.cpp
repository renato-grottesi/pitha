#include "displayapp/screens/EmergencyAlert.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <task.h>

#include "components/ble/HomeAssistantService.h"
#include "components/brightness/BrightnessController.h"
#include "components/motor/MotorController.h"
#include "displayapp/screens/BentoUi.h"
#include "systemtask/SystemTask.h"

using namespace Pinetime::Applications::Screens;

namespace {
  constexpr uint32_t kInterlockTimeoutMs = 15000u;
  constexpr uint32_t kSentToastMs = 1800u;

  void EmergencyUiEventCb(lv_obj_t* obj, lv_event_t event) {
    auto* scr = static_cast<EmergencyAlert*>(lv_obj_get_user_data(obj));
    if (scr != nullptr) {
      scr->OnUiEvent(obj, event);
    }
  }

  void MakeStepHeader(lv_obj_t* scr, uint8_t activeStep, const char* title, lv_color_t accent, lv_color_t accentBg) {
    lv_obj_t* bar = BentoUi::MakeCard(scr, 4, 4, 232, 30, 8, BentoUi::kBarBg, BentoUi::kBarBorder, 1);
    lv_obj_t* lbl = BentoUi::MakeLabel(bar, title, accent, &jetbrains_mono_14, true);
    lv_obj_align(lbl, bar, LV_ALIGN_IN_LEFT_MID, 6, 0);

    static constexpr const char* kNums[3] = {"1", "2", "3"};
    for (uint8_t i = 1u; i <= 3u; ++i) {
      const bool isCur = (i == activeStep);
      const bool isDone = (i < activeStep);
      const lv_color_t bg = isCur ? accentBg : (isDone ? BentoUi::kGreenBg : BentoUi::kSurface);
      const lv_color_t bd = isCur ? accent : (isDone ? BentoUi::kGreen : BentoUi::kBorder);
      const lv_color_t tc = isCur ? accent : (isDone ? BentoUi::kGreen : BentoUi::kMuted);
      const lv_coord_t px = static_cast<lv_coord_t>(160 + (i - 1u) * 23);
      lv_obj_t* pill = BentoUi::MakeCard(bar, px, 4, 19, 22, 5, bg, bd, 1);
      lv_obj_t* n = BentoUi::MakeLabel(pill, kNums[i - 1u], tc, &jetbrains_mono_14, true);
      lv_obj_align(n, pill, LV_ALIGN_CENTER, 0, 0);
    }
  }
}

EmergencyAlert::EmergencyAlert(Controllers::NotificationManager& notificationManager,
                               Controllers::MotorController& motorController,
                               Controllers::BrightnessController& brightnessController,
                               Controllers::HomeAssistantService* haService,
                               System::SystemTask& systemTask)
  : notificationManager {notificationManager},
    motorController {motorController},
    brightnessController {brightnessController},
    haService {haService},
    wakeLock(systemTask) {

  wakeLock.Lock();
  brightnessController.Set(Controllers::BrightnessController::Levels::High);

  PullLatestNotification();
  EnterStage(Stage::Alert);
  taskRefresh = lv_task_create(RefreshTaskCallback, 120, LV_TASK_PRIO_MID, this);
}

void EmergencyAlert::PullLatestNotification() {
  notificationManager.ClearNewNotificationFlag();
  auto notif = notificationManager.GetLastNotification();
  if (notif.valid) {
    if (hasValidNotif && notif.id != notifId) {
      notificationManager.Dismiss(notifId);
    }
    notifId = notif.id;
    hasValidNotif = true;
    const char* t = notif.Title();
    const char* m = notif.Message();
    if (t != nullptr && t[0] != '\0') {
      std::snprintf(titleBuf, sizeof(titleBuf), "%s", t);
    } else {
      std::snprintf(titleBuf, sizeof(titleBuf), "! FIRE / CO !");
    }
    if (m != nullptr && m[0] != '\0') {
      std::snprintf(bodyBuf, sizeof(bodyBuf), "%s", m);
    } else {
      std::snprintf(bodyBuf, sizeof(bodyBuf), "Emergency alarm triggered!");
    }
  } else if (!hasValidNotif) {
    std::snprintf(titleBuf, sizeof(titleBuf), "! FIRE / CO !");
    std::snprintf(bodyBuf, sizeof(bodyBuf), "Emergency alarm triggered!");
  }

  for (char& ch : titleBuf) {
    if (ch == '\n') {
      ch = ' ';
    }
  }
}

void EmergencyAlert::OnNewEmergencyNotification() {
  PullLatestNotification();
  if (stage == Stage::Sent) {
    if (hasValidNotif) {
      notificationManager.Dismiss(notifId);
      hasValidNotif = false;
    }
    return;
  }
  if (stage == Stage::Alert) {
    brightnessController.Set(Controllers::BrightnessController::Levels::High);
    motorController.StartEmergencyAlarm();
    BuildStageUi();
  }
}

EmergencyAlert::~EmergencyAlert() {
  if (taskRefresh != nullptr) {
    lv_task_del(taskRefresh);
  }
  motorController.StopRinging();
  wakeLock.Release();
  lv_obj_clean(lv_scr_act());
}

void EmergencyAlert::EnterStage(Stage next) {
  stage = next;
  const TickType_t now = xTaskGetTickCount();
  lastShownRemSec = 0xFFu;

  if (stage == Stage::Alert) {
    brightnessController.Set(Controllers::BrightnessController::Levels::High);
    motorController.StartEmergencyAlarm();
    lastStrobeTick = now;
    strobePhase = false;
  } else if (stage == Stage::Slider || stage == Stage::Confirm) {
    motorController.StopRinging();
    stageDeadlineTick = now + pdMS_TO_TICKS(kInterlockTimeoutMs);
  } else if (stage == Stage::Sent) {
    motorController.StopRinging();
    stageDeadlineTick = now + pdMS_TO_TICKS(kSentToastMs);
  }

  BuildStageUi();
}

void EmergencyAlert::BuildStageUi() {
  lv_obj_clean(lv_scr_act());
  BentoUi::SetScreenBg();

  outerFrame = nullptr;
  hazardCard = nullptr;
  lblCountdown = nullptr;
  sliderArm = nullptr;
  btnPrimary = nullptr;
  btnCancel = nullptr;

  lv_obj_t* scr = lv_scr_act();

  if (stage == Stage::Alert) {
    outerFrame = BentoUi::MakeCard(scr, 0, 0, 240, 240, 0, LV_COLOR_RED, LV_COLOR_RED, 0);
    lv_obj_t* inner = BentoUi::MakeCard(outerFrame, 5, 5, 230, 230, 14, LV_COLOR_MAKE(0x24, 0x06, 0x0B), LV_COLOR_WHITE, 2);

    lv_obj_t* banner = BentoUi::MakeCard(inner, 7, 7, 216, 34, 9, LV_COLOR_MAKE(0xE1, 0x1D, 0x48), LV_COLOR_WHITE, 1);
    lv_obj_t* lblHdr = BentoUi::MakeLabel(banner, titleBuf, LV_COLOR_WHITE, &jetbrains_mono_bold_20, false);
    lv_label_set_long_mode(lblHdr, LV_LABEL_LONG_SROLL_CIRC);
    lv_obj_set_width(lblHdr, 204);
    lv_label_set_align(lblHdr, LV_LABEL_ALIGN_CENTER);
    lv_obj_align(lblHdr, banner, LV_ALIGN_CENTER, 0, 0);

    hazardCard = BentoUi::MakeCard(inner, 7, 47, 216, 117, 12, BentoUi::kCoralBg, BentoUi::kCoral, 2);
    lv_obj_t* lblBody = BentoUi::MakeLabel(hazardCard, bodyBuf, LV_COLOR_WHITE, &jetbrains_mono_14, false);
    lv_label_set_long_mode(lblBody, LV_LABEL_LONG_BREAK);
    lv_obj_set_width(lblBody, 198);
    lv_label_set_align(lblBody, LV_LABEL_ALIGN_CENTER);
    lv_obj_align(lblBody, hazardCard, LV_ALIGN_IN_TOP_MID, 0, 12);

    lv_obj_t* lblSub = BentoUi::MakeLabel(hazardCard, "Siren + Lights ON", BentoUi::kAmber, &jetbrains_mono_14, true);
    lv_obj_align(lblSub, hazardCard, LV_ALIGN_IN_BOTTOM_MID, 0, -10);

    btnPrimary = BentoUi::MakeButton(inner, 7, 171, 216, 51, 12, BentoUi::kAmberBg, BentoUi::kAmber, 2, this, EmergencyUiEventCb);
    lv_obj_t* l1 = BentoUi::MakeLabel(btnPrimary, "FALSE ALARM?", BentoUi::kAmber, &jetbrains_mono_bold_20, true);
    lv_obj_align(l1, btnPrimary, LV_ALIGN_IN_TOP_MID, 0, 5);
    lv_obj_t* l2 = BentoUi::MakeLabel(btnPrimary, "1/3: Tap to unlock", LV_COLOR_WHITE, &jetbrains_mono_14, true);
    lv_obj_align(l2, btnPrimary, LV_ALIGN_IN_BOTTOM_MID, 0, -5);
  } else if (stage == Stage::Slider) {
    MakeStepHeader(scr, 2u, "FALSE ALARM", BentoUi::kAmber, BentoUi::kAmberBg);

    lv_obj_t* info = BentoUi::MakeCard(scr, 4, 40, 232, 72, 10, BentoUi::kSurface, BentoUi::kBorder, 1);
    lv_obj_t* l1 = BentoUi::MakeLabel(info, "DRAG SLIDER RIGHT", LV_COLOR_WHITE, &jetbrains_mono_14, true);
    lv_obj_align(l1, info, LV_ALIGN_IN_TOP_MID, 0, 8);
    lv_obj_t* l2 = BentoUi::MakeLabel(info, "Unlocks siren shutoff", BentoUi::kMuted, &jetbrains_mono_14, true);
    lv_obj_align(l2, info, LV_ALIGN_CENTER, 0, 2);
    lblCountdown = BentoUi::MakeLabel(info, "(Buzz resumes in 15s)", BentoUi::kAmber, &jetbrains_mono_14, false);
    lv_obj_align(lblCountdown, info, LV_ALIGN_IN_BOTTOM_MID, 0, -6);

    // Outer pill frame with compact inner slider so knob never clips at x=0 or x=100
    lv_obj_t* trackWrap = BentoUi::MakeCard(scr, 8, 120, 224, 58, 29, BentoUi::kBarBg, BentoUi::kAmber, 2);
    lv_obj_t* hint = BentoUi::MakeLabel(trackWrap, "SLIDE >>", BentoUi::kAmber, &jetbrains_mono_14, true);
    lv_obj_align(hint, trackWrap, LV_ALIGN_CENTER, 18, 0);

    sliderArm = lv_slider_create(scr, nullptr);
    lv_obj_set_pos(sliderArm, 26, 133);
    lv_obj_set_size(sliderArm, 188, 32);
    lv_slider_set_range(sliderArm, 0, 100);
    lv_slider_set_value(sliderArm, 0, LV_ANIM_OFF);
    lv_obj_set_user_data(sliderArm, this);
    lv_obj_set_event_cb(sliderArm, EmergencyUiEventCb);
    lv_obj_set_style_local_bg_opa(sliderArm, LV_SLIDER_PART_BG, LV_STATE_DEFAULT, LV_OPA_TRANSP);
    lv_obj_set_style_local_bg_color(sliderArm, LV_SLIDER_PART_INDIC, LV_STATE_DEFAULT, BentoUi::kAmberBg);
    lv_obj_set_style_local_bg_opa(sliderArm, LV_SLIDER_PART_INDIC, LV_STATE_DEFAULT, LV_OPA_COVER);
    lv_obj_set_style_local_radius(sliderArm, LV_SLIDER_PART_INDIC, LV_STATE_DEFAULT, 16);
    lv_obj_set_style_local_bg_color(sliderArm, LV_SLIDER_PART_KNOB, LV_STATE_DEFAULT, BentoUi::kAmber);
    lv_obj_set_style_local_border_color(sliderArm, LV_SLIDER_PART_KNOB, LV_STATE_DEFAULT, LV_COLOR_WHITE);
    lv_obj_set_style_local_border_width(sliderArm, LV_SLIDER_PART_KNOB, LV_STATE_DEFAULT, 2);
    lv_obj_set_style_local_pad_all(sliderArm, LV_SLIDER_PART_KNOB, LV_STATE_DEFAULT, 3);
    lv_obj_set_style_local_pad_all(sliderArm, LV_SLIDER_PART_KNOB, LV_STATE_PRESSED, 4);

    btnCancel = BentoUi::MakeLabeledButton(
      scr, 4, 188, 232, 47, 10, BentoUi::kSurface2, BentoUi::kBorder, 1, "BACK TO ALERT", BentoUi::kMuted, &jetbrains_mono_14, this, EmergencyUiEventCb);
  } else if (stage == Stage::Confirm) {
    MakeStepHeader(scr, 3u, "CONFIRM?", BentoUi::kGreen, BentoUi::kGreenBg);

    lv_obj_t* card = BentoUi::MakeCard(scr, 4, 40, 232, 96, 10, BentoUi::kSurface, BentoUi::kBorder, 1);
    lv_obj_t* r1 = BentoUi::MakeLabel(card, "* Extra Siren: OFF", BentoUi::kGreen, &jetbrains_mono_14, true);
    lv_obj_align(r1, card, LV_ALIGN_IN_TOP_LEFT, 10, 7);
    lv_obj_t* r2 = BentoUi::MakeLabel(card, "* Watch Alarm: CLEAR", BentoUi::kCyan, &jetbrains_mono_14, true);
    lv_obj_align(r2, card, LV_ALIGN_IN_TOP_LEFT, 10, 29);
    lv_obj_t* r3 = BentoUi::MakeLabel(card, "* Vent Boost : MAX", BentoUi::kAmber, &jetbrains_mono_14, true);
    lv_obj_align(r3, card, LV_ALIGN_IN_TOP_LEFT, 10, 51);
    lblCountdown = BentoUi::MakeLabel(card, "10m mute (15s left)", BentoUi::kMuted, &jetbrains_mono_14, false);
    lv_obj_align(lblCountdown, card, LV_ALIGN_IN_TOP_LEFT, 10, 73);

    btnPrimary = BentoUi::MakeLabeledButton(
      scr, 4, 144, 232, 50, 11, BentoUi::kGreenBg, BentoUi::kGreen, 2, "SEND FALSE ALARM", BentoUi::kGreen, &jetbrains_mono_14, this, EmergencyUiEventCb);
    btnCancel = BentoUi::MakeLabeledButton(
      scr, 4, 200, 232, 35, 9, BentoUi::kCoralBg, BentoUi::kCoral, 1, "CANCEL", BentoUi::kCoral, &jetbrains_mono_14, this, EmergencyUiEventCb);
  } else if (stage == Stage::Sent) {
    lv_obj_t* bar = BentoUi::MakeCard(scr, 4, 4, 232, 30, 8, BentoUi::kBarBg, BentoUi::kGreen, 1);
    lv_obj_t* bLbl = BentoUi::MakeLabel(bar, "PROTOCOL ACTIVE", BentoUi::kGreen, &jetbrains_mono_14, true);
    lv_obj_align(bLbl, bar, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t* card = BentoUi::MakeCard(scr, 4, 42, 232, 146, 12, BentoUi::kSurface, BentoUi::kGreen, 1);
    lv_obj_t* badge = BentoUi::MakeCard(card, 92, 14, 48, 48, 24, BentoUi::kGreenBg, BentoUi::kGreen, 2);
    lv_obj_t* okLbl = BentoUi::MakeLabel(badge, "OK", BentoUi::kGreen, &jetbrains_mono_bold_20, true);
    lv_obj_align(okLbl, badge, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t* l1 = BentoUi::MakeLabel(card, "FALSE ALARM SENT", LV_COLOR_WHITE, &jetbrains_mono_14, true);
    lv_obj_align(l1, card, LV_ALIGN_IN_TOP_MID, 0, 74);
    lv_obj_t* l2 = BentoUi::MakeLabel(card, "Siren OFF | Vent MAX", BentoUi::kGreen, &jetbrains_mono_14, true);
    lv_obj_align(l2, card, LV_ALIGN_IN_TOP_MID, 0, 98);
    lv_obj_t* l3 = BentoUi::MakeLabel(card, "Watch alarm dismissed", BentoUi::kMuted, &jetbrains_mono_14, true);
    lv_obj_align(l3, card, LV_ALIGN_IN_TOP_MID, 0, 120);

    btnPrimary = BentoUi::MakeLabeledButton(
      scr, 4, 196, 232, 39, 10, BentoUi::kCyanBg, BentoUi::kCyan, 1, "DONE", BentoUi::kCyan, &jetbrains_mono_14, this, EmergencyUiEventCb);
  }
}

void EmergencyAlert::Refresh() {
  const TickType_t now = xTaskGetTickCount();

  if (stage == Stage::Alert) {
    if ((now - lastStrobeTick) >= pdMS_TO_TICKS(240)) {
      lastStrobeTick = now;
      strobePhase = !strobePhase;
      if (outerFrame != nullptr) {
        lv_obj_set_style_local_bg_color(
          outerFrame, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, strobePhase ? LV_COLOR_MAKE(0x28, 0x04, 0x08) : LV_COLOR_RED);
      }
      if (hazardCard != nullptr) {
        lv_obj_set_style_local_border_color(
          hazardCard, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, strobePhase ? LV_COLOR_WHITE : BentoUi::kCoral);
      }
    }
    return;
  }

  const int32_t remTicks = static_cast<int32_t>(stageDeadlineTick - now);
  if (stage == Stage::Sent) {
    if (remTicks <= 0) {
      running = false;
    }
    return;
  }

  if (remTicks <= 0) {
    // 15s inactivity on Step 2 or Step 3 -> revert to Step 1 and resume waking buzz!
    EnterStage(Stage::Alert);
    return;
  }

  const uint8_t remSec = static_cast<uint8_t>((remTicks + static_cast<int32_t>(configTICK_RATE_HZ) - 1) /
                                              static_cast<int32_t>(configTICK_RATE_HZ));
  if (remSec != lastShownRemSec && lblCountdown != nullptr) {
    lastShownRemSec = remSec;
    if (stage == Stage::Slider) {
      lv_label_set_text_fmt(lblCountdown, "(Buzz resumes in %us)", static_cast<unsigned>(remSec));
      lv_obj_realign(lblCountdown);
    } else if (stage == Stage::Confirm) {
      lv_label_set_text_fmt(lblCountdown, "10m mute (%us left)", static_cast<unsigned>(remSec));
    }
  }
}

void EmergencyAlert::OnUiEvent(lv_obj_t* obj, lv_event_t event) {
  if (stage == Stage::Slider && obj == sliderArm) {
    if (event == LV_EVENT_VALUE_CHANGED) {
      stageDeadlineTick = xTaskGetTickCount() + pdMS_TO_TICKS(kInterlockTimeoutMs);
      if (lv_slider_get_value(sliderArm) >= 90) {
        motorController.RunForDuration(24);
        EnterStage(Stage::Confirm);
      }
    } else if (event == LV_EVENT_RELEASED || event == LV_EVENT_PRESS_LOST) {
      if (stage == Stage::Slider && lv_slider_get_value(sliderArm) < 90) {
        lv_slider_set_value(sliderArm, 0, LV_ANIM_OFF);
      }
    }
    return;
  }

  if (event != LV_EVENT_SHORT_CLICKED) {
    return;
  }

  if (stage == Stage::Alert && obj == btnPrimary) {
    motorController.RunForDuration(18);
    EnterStage(Stage::Slider);
    return;
  }

  if ((stage == Stage::Slider || stage == Stage::Confirm) && obj == btnCancel) {
    motorController.RunForDuration(14);
    EnterStage(Stage::Alert);
    return;
  }

  if (stage == Stage::Confirm && obj == btnPrimary) {
    if (haService != nullptr) {
      haService->SendFalseAlarm();
    }
    if (hasValidNotif) {
      notificationManager.Dismiss(notifId);
      hasValidNotif = false;
    }
    motorController.RunForDuration(32);
    EnterStage(Stage::Sent);
    return;
  }

  if (stage == Stage::Sent && obj == btnPrimary) {
    running = false;
    return;
  }
}

bool EmergencyAlert::OnTouchEvent(TouchEvents /*event*/) {
  // Block swipe-to-dismiss & accidental pillow taps across all emergency stages
  return true;
}

bool EmergencyAlert::OnButtonPushed() {
  if (stage == Stage::Slider || stage == Stage::Confirm) {
    EnterStage(Stage::Alert);
    return true;
  }
  // On Stage::Alert or Stage::Sent, physical side button silences local wrist buzz and exits
  motorController.StopRinging();
  return false;
}
