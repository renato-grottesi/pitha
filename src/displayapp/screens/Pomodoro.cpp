#include "displayapp/screens/Pomodoro.h"
#include "displayapp/screens/BentoUi.h"

using namespace Pinetime::Applications::Screens;

namespace {
  void BtnEventHandler(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<Pomodoro*>(obj->user_data);
    screen->OnButtonEvent(obj, event);
  }
}

Pomodoro::Pomodoro(Controllers::PomodoroController& pomodoroController,
                   Controllers::MotorController& motorController,
                   System::SystemTask& systemTask)
  : pomodoro {pomodoroController}, motorController {motorController}, wakeLock(systemTask) {

  BentoUi::SetScreenBg();
  lblStatus = BentoUi::MakeLabel(lv_scr_act(), "Pomodoro", LV_COLOR_WHITE, &jetbrains_mono_bold_20);
  lv_label_set_align(lblStatus, LV_LABEL_ALIGN_CENTER);
  lv_obj_align(lblStatus, lv_scr_act(), LV_ALIGN_IN_TOP_MID, 0, 8);

  // 2x2 grid for the 4 common Pomodoro session lengths
  for (size_t i = 0; i < presets.size(); i++) {
    const lv_coord_t x = (i % 2 == 0) ? 8 : 124;
    const lv_coord_t y = (i < 2) ? 44 : 142;
    btnPresets[i] = BentoUi::MakeLabeledButton(
      lv_scr_act(), x, y, 108, 88, 14, BentoUi::kSurface, BentoUi::kBorder, 1, presets[i].label, LV_COLOR_WHITE, &jetbrains_mono_bold_20, this, BtnEventHandler);
  }

  // Countdown time label (MM:SS)
  lblTime = BentoUi::MakeLabel(lv_scr_act(), "00:00", LV_COLOR_WHITE, &jetbrains_mono_76, false);
  lv_obj_align(lblTime, lv_scr_act(), LV_ALIGN_CENTER, 0, -10);

  // Stop button shown during an active session
  btnStop = BentoUi::MakeLabeledButton(lv_scr_act(), 6, 184, 228, 50, 12, BentoUi::kCoralBg, BentoUi::kCoral, 1, "Stop", BentoUi::kCoral, &jetbrains_mono_bold_20, this, BtnEventHandler);
  txtStop = lv_obj_get_child(btnStop, nullptr);

  displayedPhase = pomodoro.GetPhase();
  UpdateLayout();
  UpdateTimeDisplay(true);

  if (pomodoro.IsAlerting()) {
    OnPhaseAlert();
  }

  taskRefresh = lv_task_create(RefreshTaskCallback, LV_DISP_DEF_REFR_PERIOD, LV_TASK_PRIO_MID, this);
}

Pomodoro::~Pomodoro() {
  lv_task_del(taskRefresh);
  SilenceAlert();
  pomodoro.ClearSessionCompleted();
  lv_obj_clean(lv_scr_act());
}

void Pomodoro::OnPhaseAlert() {
  motorController.StartRinging();
  wakeLock.Lock();
  displayedPhase = pomodoro.GetPhase();
  UpdateLayout();
  UpdateTimeDisplay(true);
}

void Pomodoro::SilenceAlert() {
  if (pomodoro.IsAlerting() || motorController.IsRinging()) {
    motorController.StopRinging();
    pomodoro.ClearAlert();
    wakeLock.Release();
  }
}

void Pomodoro::UpdateLayout() {
  bool running = pomodoro.IsRunning();

  for (auto* btn : btnPresets) {
    lv_obj_set_hidden(btn, running);
  }
  lv_obj_set_hidden(lblTime, !running);
  lv_obj_set_hidden(btnStop, !running);

  if (pomodoro.GetPhase() == Controllers::PomodoroController::Phase::Work) {
    lv_label_set_text_static(lblStatus, "WORK");
    lv_obj_set_style_local_text_color(lblStatus, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kAmber);
  } else if (pomodoro.GetPhase() == Controllers::PomodoroController::Phase::Relax) {
    lv_label_set_text_static(lblStatus, "RELAX");
    lv_obj_set_style_local_text_color(lblStatus, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kGreen);
  } else {
    if (pomodoro.IsSessionCompleted()) {
      lv_label_set_text_static(lblStatus, "Relax over!");
      lv_obj_set_style_local_text_color(lblStatus, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kGreen);
    } else {
      lv_label_set_text_static(lblStatus, "Pomodoro");
      lv_obj_set_style_local_text_color(lblStatus, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
    }
  }
  lv_obj_align(lblStatus, lv_scr_act(), LV_ALIGN_IN_TOP_MID, 0, 6);
}

void Pomodoro::UpdateTimeDisplay(bool force) {
  if (!pomodoro.IsRunning()) {
    return;
  }
  displayedSeconds = pomodoro.GetRemainingSeconds();
  if (force || displayedSeconds.IsUpdated()) {
    int totalSec = static_cast<int>(displayedSeconds.Get().count());
    int mins = totalSec / 60;
    int secs = totalSec % 60;
    lv_label_set_text_fmt(lblTime, "%02d:%02d", mins, secs);
    lv_obj_align(lblTime, lv_scr_act(), LV_ALIGN_CENTER, 0, -10);
  }
}

void Pomodoro::Refresh() {
  if (pomodoro.IsAlerting()) {
    if (xTaskGetTickCount() - pomodoro.GetAlertStartTick() > pdMS_TO_TICKS(5000)) {
      SilenceAlert();
    }
  }

  if (displayedPhase != pomodoro.GetPhase()) {
    displayedPhase = pomodoro.GetPhase();
    UpdateLayout();
    UpdateTimeDisplay(true);
  } else if (pomodoro.IsRunning()) {
    UpdateTimeDisplay(false);
  }
}

void Pomodoro::OnButtonEvent(lv_obj_t* obj, lv_event_t event) {
  if (event != LV_EVENT_CLICKED) {
    return;
  }

  SilenceAlert();

  if (obj == btnStop) {
    pomodoro.Stop();
    motorController.RunUiHaptic(15);
    displayedPhase = pomodoro.GetPhase();
    UpdateLayout();
    return;
  }

  for (size_t i = 0; i < presets.size(); i++) {
    if (obj == btnPresets[i]) {
      pomodoro.StartSession(std::chrono::minutes(presets[i].workMinutes),
                            std::chrono::minutes(presets[i].relaxMinutes));
      motorController.RunUiHaptic(15);
      displayedPhase = pomodoro.GetPhase();
      UpdateLayout();
      UpdateTimeDisplay(true);
      return;
    }
  }
}
