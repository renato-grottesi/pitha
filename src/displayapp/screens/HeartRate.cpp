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
  const uint8_t initHr = heartRateController.HeartRate();
  const uint8_t initAvg = heartRateController.LastBurstAvg();
  const bool initActive = (heartRateController.State() == Controllers::HeartRateController::States::Running && initHr > 0);
  label_hr = BentoUi::MakeLabel(lv_scr_act(), "---", initActive ? BentoUi::kCoral : BentoUi::kMuted, &jetbrains_mono_76, false);
  if (initActive) {
    lv_label_set_text_fmt(label_hr, "%03d", initHr);
  } else if (initAvg > 0) {
    lv_label_set_text_fmt(label_hr, "%03d", initAvg);
  }
  lv_obj_align(label_hr, nullptr, LV_ALIGN_CENTER, 0, -34);

  label_bpm = BentoUi::MakeLabel(lv_scr_act(), "Heart rate BPM", BentoUi::kMuted, &jetbrains_mono_14);
  lv_obj_align(label_bpm, label_hr, LV_ALIGN_OUT_TOP_MID, 0, -14);

  const char* initStatus = (!isHrRunning && initAvg > 0) ? "Last burst avg" : ToString(heartRateController.State());
  label_status = BentoUi::MakeLabel(lv_scr_act(), initStatus, BentoUi::kMuted, &jetbrains_mono_14);
  lv_obj_align(label_status, label_hr, LV_ALIGN_OUT_BOTTOM_MID, 0, 10);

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
  lastAvg = heartRateController.LastBurstAvg();

  const bool stateUpdated = lastState.IsUpdated();
  const bool hrUpdated = lastHr.IsUpdated();
  const bool avgUpdated = lastAvg.IsUpdated();

  if (stateUpdated || hrUpdated || avgUpdated) {
    const auto state = lastState.Get();
    const uint8_t hr = lastHr.Get();
    const uint8_t avg = lastAvg.Get();
    const bool active = (state == Controllers::HeartRateController::States::Running && hr > 0);
    const uint8_t displayHr = active ? hr : avg;

    lv_obj_set_style_local_text_color(label_hr, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, active ? BentoUi::kCoral : BentoUi::kMuted);
    if (displayHr > 0) {
      lv_label_set_text_fmt(label_hr, "%03d", displayHr);
    } else {
      lv_label_set_text_static(label_hr, "---");
    }

    if (stateUpdated || avgUpdated) {
      const char* status = (state == Controllers::HeartRateController::States::Stopped && avg > 0) ? "Last burst avg" : ToString(state);
      lv_label_set_text_static(label_status, status);
      lv_obj_align(label_status, label_hr, LV_ALIGN_OUT_BOTTOM_MID, 0, 10);
      UpdateStartStopButton(state != Controllers::HeartRateController::States::Stopped);
    }
  }
}

void HeartRate::OnStartStopEvent(lv_event_t event) {
  if (event == LV_EVENT_CLICKED) {
    if (heartRateController.State() == Controllers::HeartRateController::States::Stopped) {
      heartRateController.Enable();
      UpdateStartStopButton(heartRateController.State() != Controllers::HeartRateController::States::Stopped);
      wakeLock.Lock();
    } else {
      heartRateController.Disable();
      UpdateStartStopButton(heartRateController.State() != Controllers::HeartRateController::States::Stopped);
      wakeLock.Release();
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
