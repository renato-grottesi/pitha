#include "displayapp/screens/Timer.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"
#include "displayapp/screens/BentoUi.h"
#include <lvgl/lvgl.h>

using namespace Pinetime::Applications::Screens;

static void btnEventHandler(lv_obj_t* obj, lv_event_t event) {
  auto* screen = static_cast<Timer*>(obj->user_data);
  if (event == LV_EVENT_PRESSED) {
    screen->ButtonPressed();
  } else if (event == LV_EVENT_RELEASED || event == LV_EVENT_PRESS_LOST) {
    screen->MaskReset();
  } else if (event == LV_EVENT_SHORT_CLICKED) {
    screen->ToggleRunning();
  }
}

Timer::Timer(Controllers::Timer& timerController, Controllers::MotorController& motorController, System::SystemTask& systemTask)
  : timer {timerController}, motorController {motorController}, wakeLock(systemTask) {

  BentoUi::SetScreenBg();
  lv_obj_t* colonLabel = BentoUi::MakeLabel(lv_scr_act(), ":", LV_COLOR_WHITE, &jetbrains_mono_76);
  lv_obj_align(colonLabel, lv_scr_act(), LV_ALIGN_CENTER, 0, -29);

  minuteCounter.Create();
  secondCounter.Create();
  lv_obj_align(minuteCounter.GetObject(), nullptr, LV_ALIGN_IN_TOP_LEFT, 0, 0);
  lv_obj_align(secondCounter.GetObject(), nullptr, LV_ALIGN_IN_TOP_RIGHT, 0, 0);

  highlightObjectMask = lv_objmask_create(lv_scr_act(), nullptr);
  lv_obj_set_size(highlightObjectMask, 240, 50);
  lv_obj_align(highlightObjectMask, lv_scr_act(), LV_ALIGN_IN_BOTTOM_MID, 0, 0);

  lv_draw_mask_line_param_t tmpMaskLine;

  lv_draw_mask_line_points_init(&tmpMaskLine, 0, 0, 0, 240, LV_DRAW_MASK_LINE_SIDE_LEFT);
  highlightMask = lv_objmask_add_mask(highlightObjectMask, &tmpMaskLine);

  lv_obj_t* btnHighlight = lv_obj_create(highlightObjectMask, nullptr);
  BentoUi::StyleCard(btnHighlight, BentoUi::kAmber, BentoUi::kAmber, 0, 14);
  lv_obj_set_size(btnHighlight, LV_HOR_RES, 50);
  lv_obj_align(btnHighlight, lv_scr_act(), LV_ALIGN_IN_BOTTOM_MID, 0, 0);

  btnObjectMask = lv_objmask_create(lv_scr_act(), nullptr);
  lv_obj_set_size(btnObjectMask, 240, 50);
  lv_obj_align(btnObjectMask, lv_scr_act(), LV_ALIGN_IN_BOTTOM_MID, 0, 0);

  lv_draw_mask_line_points_init(&tmpMaskLine, 0, 0, 0, 240, LV_DRAW_MASK_LINE_SIDE_RIGHT);
  btnMask = lv_objmask_add_mask(btnObjectMask, &tmpMaskLine);

  btnPlayPause = BentoUi::MakeButton(btnObjectMask, 0, 0, LV_HOR_RES, 50, 14, BentoUi::kSurface, BentoUi::kBorder, 1, this, btnEventHandler);

  // Create the label as a child of the button so it stays centered by default
  txtPlayPause = BentoUi::MakeLabel(btnPlayPause, "", LV_COLOR_WHITE);

  auto timerStatus = timer.GetTimerState();

  if (timerStatus && timerStatus->expired) {
    SetTimerRinging();
  } else if (timer.IsRunning()) {
    SetTimerRunning();
  } else {
    SetTimerStopped();
  }

  taskRefresh = lv_task_create(RefreshTaskCallback, LV_DISP_DEF_REFR_PERIOD, LV_TASK_PRIO_MID, this);
}

Timer::~Timer() {
  lv_task_del(taskRefresh);

  // If timer has expired, reset it when leaving the screen
  auto timerStatus = timer.GetTimerState();
  if (timerStatus && timerStatus->expired) {
    motorController.StopRinging();
    timer.ResetExpiredTime();
  }

  lv_obj_clean(lv_scr_act());
}

void Timer::ButtonPressed() {
  pressTime = xTaskGetTickCount();
  buttonPressing = true;
}

void Timer::MaskReset() {
  buttonPressing = false;
  // A click event is processed before a release event,
  // so the release event would override the "Pause" text without this check
  if (!timer.IsRunning()) {
    lv_label_set_text_static(txtPlayPause, "Start");
  }
  maskPosition = 0;
  UpdateMask();
}

void Timer::UpdateMask() {
  lv_draw_mask_line_param_t maskLine;

  lv_draw_mask_line_points_init(&maskLine, maskPosition, 0, maskPosition, 240, LV_DRAW_MASK_LINE_SIDE_LEFT);
  lv_objmask_update_mask(highlightObjectMask, highlightMask, &maskLine);

  lv_draw_mask_line_points_init(&maskLine, maskPosition, 0, maskPosition, 240, LV_DRAW_MASK_LINE_SIDE_RIGHT);
  lv_objmask_update_mask(btnObjectMask, btnMask, &maskLine);
}

void Timer::Refresh() {
  auto timerStatus = timer.GetTimerState();

  if (timerStatus && timerStatus->expired) {
    // Timer exists and has expired, so we're in ringing mode
    DisplayTime();

    if (timerStatus->distanceToExpiry.count() > 10000 && motorController.IsRinging()) {
      // Stop buzzing after 10 seconds, but continue the counter
      motorController.StopRinging();
      wakeLock.Release();
    }

    // Reset timer after 1 minute
    if (timerStatus->distanceToExpiry.count() > 60000) {
      Reset();
    }
  } else if (timer.IsRunning()) {
    DisplayTime();
  } else if (buttonPressing && xTaskGetTickCount() - pressTime > pdMS_TO_TICKS(150)) {
    lv_label_set_text_static(txtPlayPause, "Reset");
    maskPosition += 15;
    if (maskPosition > 240) {
      MaskReset();
      motorController.RunUiHaptic(15);
      Reset();
    } else {
      UpdateMask();
    }
  }
}

void Timer::DisplayTime() {
  displaySeconds =
    std::chrono::duration_cast<std::chrono::seconds>(timer.GetTimerState().value_or(Controllers::Timer::TimerStatus {}).distanceToExpiry);
  if (displaySeconds.IsUpdated()) {
    minuteCounter.SetValue(displaySeconds.Get().count() / 60);
    secondCounter.SetValue(displaySeconds.Get().count() % 60);
  }
}

void Timer::SetTimerRunning() {
  minuteCounter.HideControls();
  secondCounter.HideControls();
  lv_label_set_text_static(txtPlayPause, "Pause");
  BentoUi::StyleButton(btnPlayPause, BentoUi::kSurface, BentoUi::kAmber, 1, 14);
  lv_obj_set_style_local_text_color(txtPlayPause, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kAmber);
}

void Timer::SetTimerStopped() {
  minuteCounter.ShowControls();
  secondCounter.ShowControls();
  lv_label_set_text_static(txtPlayPause, "Start");
  BentoUi::StyleButton(btnPlayPause, BentoUi::kGreenBg, BentoUi::kGreen, 1, 14);
  lv_obj_set_style_local_text_color(txtPlayPause, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kGreen);
}

void Timer::SetTimerRinging() {
  motorController.StartRinging();
  wakeLock.Lock();
  minuteCounter.HideControls();
  secondCounter.HideControls();
  lv_label_set_text_static(txtPlayPause, "Reset");
  BentoUi::StyleButton(btnPlayPause, BentoUi::kCoralBg, BentoUi::kCoral, 2, 14);
  lv_obj_set_style_local_text_color(txtPlayPause, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kCoral);
}

void Timer::ToggleRunning() {
  auto timerStatus = timer.GetTimerState();
  if (timerStatus && timerStatus->expired) {
    motorController.StopRinging();
    motorController.RunUiHaptic(15);
    Reset();
  } else if (timer.IsRunning()) {
    DisplayTime();
    timer.StopTimer();
    motorController.RunUiHaptic(15);
    SetTimerStopped();
  } else if (secondCounter.GetValue() + minuteCounter.GetValue() > 0) {
    auto timerDuration = std::chrono::minutes(minuteCounter.GetValue()) + std::chrono::seconds(secondCounter.GetValue());
    timer.StartTimer(timerDuration);
    motorController.RunUiHaptic(15);
    Refresh();
    SetTimerRunning();
  }
}

void Timer::Reset() {
  timer.ResetExpiredTime();
  DisplayTime();
  SetTimerStopped();
}
