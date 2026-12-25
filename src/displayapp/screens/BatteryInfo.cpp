#include "displayapp/screens/BatteryInfo.h"
#include "displayapp/DisplayApp.h"
#include "components/battery/BatteryController.h"
#include "displayapp/screens/BentoUi.h"

using namespace Pinetime::Applications::Screens;

BatteryInfo::BatteryInfo(const Pinetime::Controllers::Battery& batteryController) : batteryController {batteryController} {

  BentoUi::SetScreenBg();
  chargingArc = lv_arc_create(lv_scr_act(), nullptr);
  lv_arc_set_rotation(chargingArc, 270);
  lv_arc_set_bg_angles(chargingArc, 0, 360);
  lv_arc_set_adjustable(chargingArc, false);
  lv_obj_set_size(chargingArc, 180, 180);
  lv_obj_align(chargingArc, nullptr, LV_ALIGN_CENTER, 0, -28);
  BentoUi::StyleArc(chargingArc, BentoUi::kSurface, BentoUi::kGreen, 12);

  status = BentoUi::MakeLabel(lv_scr_act(), "", BentoUi::kMuted, nullptr, false);
  lv_label_set_align(status, LV_LABEL_ALIGN_CENTER);
  lv_obj_align(status, nullptr, LV_ALIGN_IN_BOTTOM_MID, 0, -34);
  lv_obj_set_auto_realign(status, true);

  percent = BentoUi::MakeLabel(lv_scr_act(), "", LV_COLOR_WHITE, &jetbrains_mono_42, false);
  lv_label_set_align(percent, LV_LABEL_ALIGN_LEFT);
  lv_obj_align(percent, chargingArc, LV_ALIGN_CENTER, 0, 0);
  lv_obj_set_auto_realign(percent, true);

  voltage = BentoUi::MakeLabel(lv_scr_act(), "", BentoUi::kAmber, &jetbrains_mono_14, false);
  lv_label_set_align(voltage, LV_LABEL_ALIGN_CENTER);
  lv_obj_align(voltage, nullptr, LV_ALIGN_IN_BOTTOM_MID, 0, -10);
  lv_obj_set_auto_realign(voltage, true);

  Refresh();
  taskRefresh = lv_task_create(RefreshTaskCallback, 500, LV_TASK_PRIO_MID, this);
}

BatteryInfo::~BatteryInfo() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void BatteryInfo::Refresh() {

  batteryPercent = batteryController.PercentRemaining();
  batteryVoltage = batteryController.Voltage();
  batteryCharging = batteryController.IsCharging();

  if (batteryPercent.IsUpdated() || batteryCharging.IsUpdated()) {
    uint8_t battPercent = batteryPercent.Get();
    if (batteryCharging.Get()) {
      lv_obj_set_style_local_line_color(chargingArc, LV_ARC_PART_INDIC, LV_STATE_DEFAULT, BentoUi::kGreen);
      lv_label_set_text_static(status, "Charging");
    } else if (battPercent == 100) {
      lv_obj_set_style_local_line_color(chargingArc, LV_ARC_PART_INDIC, LV_STATE_DEFAULT, BentoUi::kCyan);
      lv_label_set_text_static(status, "Fully charged");
    } else if (battPercent > 15) {
      lv_obj_set_style_local_line_color(chargingArc, LV_ARC_PART_INDIC, LV_STATE_DEFAULT, BentoUi::kGreen);
      lv_label_set_text_static(status, "Discharging");
    } else if (battPercent > 5) {
      lv_obj_set_style_local_line_color(chargingArc, LV_ARC_PART_INDIC, LV_STATE_DEFAULT, BentoUi::kAmber);
      lv_label_set_text_static(status, "Battery low");
    } else {
      lv_obj_set_style_local_line_color(chargingArc, LV_ARC_PART_INDIC, LV_STATE_DEFAULT, BentoUi::kCoral);
      lv_label_set_text_static(status, "Battery critical");
    }
    lv_label_set_text_fmt(percent, "%i%%", battPercent);
    lv_arc_set_value(chargingArc, battPercent);
  }

  if (batteryVoltage.IsUpdated()) {
    uint16_t battVolts = batteryVoltage.Get();
    lv_label_set_text_fmt(voltage, "%1i.%02i volts", battVolts / 1000, battVolts % 1000 / 10);
  }
}
