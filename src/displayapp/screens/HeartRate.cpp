#include "displayapp/screens/HeartRate.h"
#include <lvgl/lvgl.h>
#include <components/heartrate/HeartRateController.h>

#include "displayapp/DisplayApp.h"
#include "displayapp/screens/BentoUi.h"

using namespace Pinetime::Applications::Screens;

namespace {
  const char* ToString(Pinetime::Controllers::HeartRateController::States s) {
    switch (s) {
      case Pinetime::Controllers::HeartRateController::States::NotEnoughData:
        return "Not enough data,\nplease wait...";
      case Pinetime::Controllers::HeartRateController::States::NoTouch:
        return "No touch detected";
      case Pinetime::Controllers::HeartRateController::States::Running:
        return "Measuring...";
      case Pinetime::Controllers::HeartRateController::States::Stopped:
        return "Stopped";
    }
    return "";
  }

  void btnStartStopEventHandler(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<HeartRate*>(obj->user_data);
    screen->OnStartStopEvent(event);
  }
}

HeartRate::HeartRate(Controllers::HeartRateController& heartRateController, System::SystemTask& systemTask)
  : heartRateController {heartRateController}, wakeLock(systemTask) {
  BentoUi::SetScreenBg();
  bool isHrRunning = heartRateController.State() != Controllers::HeartRateController::States::Stopped;
  label_hr = BentoUi::MakeLabel(lv_scr_act(), "---", isHrRunning ? BentoUi::kCoral : BentoUi::kMuted, &jetbrains_mono_76, false);
  lv_obj_align(label_hr, nullptr, LV_ALIGN_CENTER, 0, -34);

  label_bpm = BentoUi::MakeLabel(lv_scr_act(), "Heart rate BPM", BentoUi::kMuted, &jetbrains_mono_14);
  lv_obj_align(label_bpm, label_hr, LV_ALIGN_OUT_TOP_MID, 0, -14);

  label_status = BentoUi::MakeLabel(lv_scr_act(), ToString(Pinetime::Controllers::HeartRateController::States::NotEnoughData), BentoUi::kMuted, &jetbrains_mono_14);
  lv_obj_align(label_status, label_hr, LV_ALIGN_OUT_BOTTOM_MID, 0, 8);

  btn_startStop = BentoUi::MakeLabeledButton(lv_scr_act(), 10, 184, 220, 48, 12, BentoUi::kGreenBg, BentoUi::kGreen, 1, "Start", BentoUi::kGreen, &jetbrains_mono_bold_20, this, btnStartStopEventHandler);
  label_startStop = lv_obj_get_child(btn_startStop, nullptr);
  UpdateStartStopButton(isHrRunning);
  if (isHrRunning) {
    wakeLock.Lock();
  }

  taskRefresh = lv_task_create(RefreshTaskCallback, 100, LV_TASK_PRIO_MID, this);
}

HeartRate::~HeartRate() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void HeartRate::Refresh() {
  lastState = heartRateController.State();
  lastHr = heartRateController.HeartRate();

  const bool stateUpdated = lastState.IsUpdated();
  const bool hrUpdated = lastHr.IsUpdated();

  if (stateUpdated || hrUpdated) {
    const auto state = lastState.Get();
    const uint8_t hr = lastHr.Get();
    if (state == Controllers::HeartRateController::States::NoTouch || state == Controllers::HeartRateController::States::NotEnoughData ||
        hr == 0) {
      lv_label_set_text_static(label_hr, "---");
    } else {
      lv_label_set_text_fmt(label_hr, "%03d", hr);
    }
  }

  if (stateUpdated) {
    lv_label_set_text_static(label_status, ToString(lastState.Get()));
    lv_obj_align(label_status, label_hr, LV_ALIGN_OUT_BOTTOM_MID, 0, 10);
  }
}

void HeartRate::OnStartStopEvent(lv_event_t event) {
  if (event == LV_EVENT_CLICKED) {
    if (heartRateController.State() == Controllers::HeartRateController::States::Stopped) {
      heartRateController.Enable();
      UpdateStartStopButton(heartRateController.State() != Controllers::HeartRateController::States::Stopped);
      wakeLock.Lock();
      lv_obj_set_style_local_text_color(label_hr, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kCoral);
    } else {
      heartRateController.Disable();
      UpdateStartStopButton(heartRateController.State() != Controllers::HeartRateController::States::Stopped);
      wakeLock.Release();
      lv_obj_set_style_local_text_color(label_hr, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kMuted);
    }
  }
}

void HeartRate::UpdateStartStopButton(bool isRunning) {
  if (isRunning) {
    lv_label_set_text_static(label_startStop, "Stop");
    BentoUi::StyleButton(btn_startStop, BentoUi::kCoralBg, BentoUi::kCoral, 1, 12);
    lv_obj_set_style_local_text_color(label_startStop, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kCoral);
  } else {
    lv_label_set_text_static(label_startStop, "Start");
    BentoUi::StyleButton(btn_startStop, BentoUi::kGreenBg, BentoUi::kGreen, 1, 12);
    lv_obj_set_style_local_text_color(label_startStop, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kGreen);
  }
}
