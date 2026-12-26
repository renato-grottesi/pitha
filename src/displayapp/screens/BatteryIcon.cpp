#include <cstdint>
#include <cmath>
#include "displayapp/screens/BatteryIcon.h"
#include "displayapp/screens/Symbols.h"
#include "displayapp/InfiniTimeTheme.h"
#include <lvgl/src/lv_misc/lv_color.h>

using namespace Pinetime::Applications::Screens;

BatteryIcon::BatteryIcon(bool colorOnLowBattery) : colorOnLowBattery {colorOnLowBattery} {};

void BatteryIcon::Create(lv_obj_t* parent) {
  batteryImg = lv_obj_create(parent, nullptr);
  lv_obj_set_size(batteryImg, 12, 20);
  lv_obj_set_click(batteryImg, false);
  lv_obj_set_style_local_bg_opa(batteryImg, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, LV_OPA_TRANSP);
  lv_obj_set_style_local_border_width(batteryImg, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 0);
  lv_obj_set_style_local_radius(batteryImg, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 0);

  batteryTip = lv_obj_create(batteryImg, nullptr);
  lv_obj_set_size(batteryTip, 6, 2);
  lv_obj_set_pos(batteryTip, 3, 0);
  lv_obj_set_click(batteryTip, false);
  lv_obj_set_style_local_bg_opa(batteryTip, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, LV_OPA_COVER);
  lv_obj_set_style_local_bg_color(batteryTip, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
  lv_obj_set_style_local_border_width(batteryTip, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 0);
  lv_obj_set_style_local_radius(batteryTip, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 0);

  batteryBody = lv_obj_create(batteryImg, nullptr);
  lv_obj_set_size(batteryBody, 12, 18);
  lv_obj_set_pos(batteryBody, 0, 2);
  lv_obj_set_click(batteryBody, false);
  lv_obj_set_style_local_bg_opa(batteryBody, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, LV_OPA_TRANSP);
  lv_obj_set_style_local_border_width(batteryBody, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 2);
  lv_obj_set_style_local_border_color(batteryBody, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
  lv_obj_set_style_local_radius(batteryBody, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 0);

  batteryJuice = lv_obj_create(batteryImg, nullptr);
  lv_obj_set_width(batteryJuice, 8);
  lv_obj_set_click(batteryJuice, false);
  lv_obj_align(batteryJuice, nullptr, LV_ALIGN_IN_BOTTOM_RIGHT, -2, -2);
  lv_obj_set_style_local_bg_opa(batteryJuice, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, LV_OPA_COVER);
  lv_obj_set_style_local_bg_color(batteryJuice, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
  lv_obj_set_style_local_border_width(batteryJuice, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 0);
  lv_obj_set_style_local_radius(batteryJuice, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 0);
}

lv_obj_t* BatteryIcon::GetObject() {
  return batteryImg;
}

void BatteryIcon::SetBatteryPercentage(uint8_t percentage) {
  lv_obj_set_height(batteryJuice, percentage * 14 / 100);
  lv_obj_realign(batteryJuice);
  if (colorOnLowBattery) {
    static constexpr int lowBatteryThreshold = 15;
    static constexpr int criticalBatteryThreshold = 5;
    if (percentage > lowBatteryThreshold) {
      SetColor(LV_COLOR_WHITE);
    } else if (percentage > criticalBatteryThreshold) {
      SetColor(LV_COLOR_ORANGE);
    } else {
      SetColor(Colors::deepOrange);
    }
  }
}

void BatteryIcon::SetColor(lv_color_t color) {
  lv_obj_set_style_local_bg_color(batteryTip, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, color);
  lv_obj_set_style_local_border_color(batteryBody, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, color);
  lv_obj_set_style_local_bg_color(batteryJuice, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, color);
}

const char* BatteryIcon::GetPlugIcon(bool isCharging) {
  if (isCharging)
    return Symbols::plug;
  else
    return "";
}

lv_color_t BatteryIcon::ColorFromPercentage(int batteryPercent) {
  // HSV color model has red at 0° and green at 120°.
  // We lock saturation and brightness at 100% and traverse the cylinder
  // between red and green, thus avoiding the darker RGB on medium battery
  // charges and giving us a much nicer color range.
  const float normalizedPercent = batteryPercent / 100.0f;
  // Follow -e^{-4x} + 1 curve: begins going yellow around 25%, yellow around 15%, red around 5%
  const uint8_t hue = (-std::exp(-4.0f * normalizedPercent) + 1.0f) * 120.0f;
  return lv_color_hsv_to_rgb(hue, 100, 100);
}
