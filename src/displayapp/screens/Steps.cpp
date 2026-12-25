#include "displayapp/screens/Steps.h"
#include <lvgl/lvgl.h>
#include "displayapp/DisplayApp.h"
#include "displayapp/screens/BentoUi.h"

using namespace Pinetime::Applications::Screens;

using Days = Pinetime::Controllers::MotionController::Days;

static void lap_event_handler(lv_obj_t* obj, lv_event_t event) {
  auto* steps = static_cast<Steps*>(obj->user_data);
  steps->lapBtnEventHandler(event);
}

Steps::Steps(Controllers::MotionController& motionController, Controllers::Settings& settingsController)
  : motionController {motionController}, settingsController {settingsController} {

  BentoUi::SetScreenBg();
  stepsArc = lv_arc_create(lv_scr_act(), nullptr);
  BentoUi::StyleArc(stepsArc, BentoUi::kSurface, BentoUi::kCyan, 10);
  lv_arc_set_end_angle(stepsArc, 200);
  lv_obj_set_size(stepsArc, 232, 232);
  lv_arc_set_range(stepsArc, 0, 500);
  lv_obj_align(stepsArc, nullptr, LV_ALIGN_CENTER, 0, 0);

  lSteps = BentoUi::MakeLabel(lv_scr_act(), "", BentoUi::kGreen, &jetbrains_mono_42, false);
  lv_obj_align(lSteps, nullptr, LV_ALIGN_CENTER, 0, -40);
  lv_obj_set_auto_realign(lSteps, true);

  lv_obj_t* lstepsL = BentoUi::MakeLabel(lv_scr_act(), "Steps", BentoUi::kMuted, &jetbrains_mono_14);
  lv_obj_align(lstepsL, lSteps, LV_ALIGN_OUT_BOTTOM_MID, 0, 0);

  lStepsYesterday = BentoUi::MakeLabel(lv_scr_act(), "", BentoUi::kMuted, nullptr, false);
  lv_label_set_align(lStepsYesterday, LV_LABEL_ALIGN_CENTER);
  lv_obj_align(lStepsYesterday, lSteps, LV_ALIGN_OUT_BOTTOM_MID, 0, 20);
  lv_obj_set_auto_realign(lStepsYesterday, true);

  lStepsGoal = BentoUi::MakeLabel(lv_scr_act(), "", BentoUi::kCyan, nullptr, false);
  lv_label_set_align(lStepsGoal, LV_LABEL_ALIGN_CENTER);
  lv_obj_align(lStepsGoal, lSteps, LV_ALIGN_OUT_BOTTOM_MID, 0, 40);
  lv_obj_set_auto_realign(lStepsGoal, true);

  resetBtn = BentoUi::MakeLabeledButton(lv_scr_act(), 60, 186, 120, 44, 12, BentoUi::kSurface, BentoUi::kBorder, 1, "Reset", LV_COLOR_WHITE, &jetbrains_mono_14, this, lap_event_handler);
  resetButtonLabel = lv_obj_get_child(resetBtn, nullptr);

  tripLabel = BentoUi::MakeLabel(lv_scr_act(), "", BentoUi::kAmber, nullptr, false);
  lv_obj_align(tripLabel, lStepsGoal, LV_ALIGN_IN_LEFT_MID, 0, 20);
  lv_obj_set_auto_realign(tripLabel, true);

  Refresh();
  taskRefresh = lv_task_create(RefreshTaskCallback, 250, LV_TASK_PRIO_MID, this);
}

Steps::~Steps() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void Steps::Refresh() {
  stepsCount = motionController.NbSteps();
  currentTripSteps = motionController.GetTripSteps();
  stepsGoal = settingsController.GetStepsGoal();

  if (stepsCount.IsUpdated() || stepsGoal.IsUpdated()) {
    lv_label_set_text_fmt(lSteps, "%lu", stepsCount.Get());
    lv_label_set_text_fmt(lStepsGoal, "Goal: %5lu", stepsGoal.Get());
    lv_label_set_text_fmt(lStepsYesterday, "Yest: %5lu", motionController.NbSteps(Days::Yesterday));
    lv_arc_set_value(stepsArc, int16_t(500 * stepsCount.Get() / stepsGoal.Get()));
  }

  if (currentTripSteps.IsUpdated()) {
    if (currentTripSteps.Get() < 100000) {
      lv_label_set_text_fmt(tripLabel, "Trip: %5li", currentTripSteps.Get());
    } else {
      lv_label_set_text_fmt(tripLabel, "Trip: 99999+");
    }
  }
}

void Steps::lapBtnEventHandler(lv_event_t event) {
  if (event != LV_EVENT_CLICKED) {
    return;
  }
  motionController.ResetTrip();
  Refresh();
}
