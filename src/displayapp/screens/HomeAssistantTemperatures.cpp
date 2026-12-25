#include "displayapp/screens/HomeAssistantTemperatures.h"
#include <cstdlib>
#include <cstring>
#include "displayapp/screens/BentoUi.h"
#include "displayapp/screens/Symbols.h"

using namespace Pinetime::Applications::Screens;

HomeAssistantTemperatures::HomeAssistantTemperatures(Controllers::HomeAssistantService& haService) : haService {haService} {
  haService.NotifyScreenOpen(4);
  lastSeenVersion = haService.GetTempsVersion();
  BentoUi::SetScreenBg();

  lv_obj_t* title = BentoUi::MakeLabel(lv_scr_act(), "", BentoUi::kAmber, &jetbrains_mono_bold_20, false);
  lv_label_set_text_fmt(title, "%s TEMPERATURES", Symbols::tempHigh);
  lv_obj_align(title, lv_scr_act(), LV_ALIGN_IN_TOP_MID, 0, 5);

  for (uint8_t i = 0; i < Controllers::HomeAssistantService::NumTemps; ++i) {
    const lv_coord_t yPos = static_cast<lv_coord_t>(34 + i * 34);

    lv_obj_t* rowBg = BentoUi::MakeCard(lv_scr_act(), 6, yPos, 228, 30, 8, BentoUi::kSurface, BentoUi::kBorder, 1);

    lv_obj_t* nLbl = BentoUi::MakeLabel(rowBg, "", LV_COLOR_WHITE, nullptr, false);
    lv_obj_align(nLbl, rowBg, LV_ALIGN_IN_LEFT_MID, 8, 0);

    lv_obj_t* vLbl = BentoUi::MakeLabel(rowBg, "--.-\xC2\xB0" "C", BentoUi::kMuted, nullptr, false);
    lv_obj_align(vLbl, rowBg, LV_ALIGN_IN_RIGHT_MID, -8, 0);
    lv_obj_set_auto_realign(vLbl, true);

    rowBgs[i] = rowBg;
    nameLabels[i] = nLbl;
    valLabels[i] = vLbl;
  }

  UpdateRows();
  taskRefresh = lv_task_create(RefreshTaskCallback, 50, LV_TASK_PRIO_LOW, this);
}

HomeAssistantTemperatures::~HomeAssistantTemperatures() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void HomeAssistantTemperatures::UpdateRows() {
  uint8_t visIdx = 0;
  for (uint8_t i = 0; i < Controllers::HomeAssistantService::NumTemps; ++i) {
    const auto& sensor = haService.GetTempSensor(i);
    const bool hidden = Controllers::HomeAssistantService::IsSlotHidden(sensor.name);
    lv_obj_set_hidden(rowBgs[i], hidden);
    if (!hidden) {
      lv_obj_set_pos(rowBgs[i], 6, static_cast<lv_coord_t>(34 + visIdx * 34));
      ++visIdx;
    }

    auto& cache = tempCache[i];
    if (cache.initialized && cache.valid == sensor.valid && (!sensor.valid || cache.tempX10 == sensor.tempX10) &&
        std::strcmp(cache.name, sensor.name) == 0) {
      continue;
    }

    if (!hidden) {
      const bool needsStyle = !cache.initialized || Controllers::HomeAssistantService::IsSlotHidden(cache.name);
      if (needsStyle || std::strcmp(cache.name, sensor.name) != 0) {
        lv_label_set_text_fmt(nameLabels[i], "%s", sensor.name);
      }

      if (needsStyle || cache.valid != sensor.valid || (sensor.valid && cache.tempX10 != sensor.tempX10)) {
        if (needsStyle || cache.valid != sensor.valid) {
          lv_obj_set_style_local_text_color(valLabels[i],
                                            LV_LABEL_PART_MAIN,
                                            LV_STATE_DEFAULT,
                                            sensor.valid ? BentoUi::kGreen : BentoUi::kMuted);
        }

        if (sensor.valid) {
          const int16_t absX10 = std::abs(sensor.tempX10);
          lv_label_set_text_fmt(valLabels[i],
                                "%s%d.%d\xC2\xB0" "C",
                                (sensor.tempX10 < 0) ? "-" : "",
                                absX10 / 10,
                                absX10 % 10);
        } else {
          lv_label_set_text_static(valLabels[i], "--.-\xC2\xB0" "C");
        }
      }
    }

    std::strncpy(cache.name, sensor.name, sizeof(cache.name) - 1);
    cache.name[sizeof(cache.name) - 1] = '\0';
    cache.valid = sensor.valid;
    cache.tempX10 = sensor.tempX10;
    cache.initialized = true;
  }
}

bool HomeAssistantTemperatures::OnTouchEvent(TouchEvents event) {
  if (event == TouchEvents::Tap) {
    haService.NotifyScreenOpen(4);
    return true;
  }
  return false;
}

void HomeAssistantTemperatures::Refresh() {
  const uint32_t ver = haService.GetTempsVersion();
  if (ver != lastSeenVersion) {
    lastSeenVersion = ver;
    UpdateRows();
  }
}
