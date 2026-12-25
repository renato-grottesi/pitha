#include "displayapp/screens/CookingTimer.h"
#include "displayapp/screens/BentoUi.h"

using namespace Pinetime::Applications::Screens;

namespace {
  void CookingEventHandler(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<CookingTimer*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnButtonEvent(obj, event);
    }
  }
}

CookingTimer::CookingTimer(Controllers::CookingTimerController& cookingTimer,
                           Controllers::MotorController& motorController,
                           System::SystemTask& systemTask)
  : cookingTimer {cookingTimer}, motorController {motorController}, wakeLock(systemTask) {

  BentoUi::SetScreenBg();

  // ---- 1. 2x2 Circular Burner Grid View ----
  gridContainer = BentoUi::MakeCard(lv_scr_act(), 0, 0, 240, 240, 0, BentoUi::kScreenBg, BentoUi::kScreenBg, 0);

  for (uint8_t i = 0; i < Controllers::CookingTimerController::NumPlates; ++i) {
    const uint8_t col = i % 2;
    const uint8_t row = i / 2;

    lv_obj_t* btn = BentoUi::MakeLabeledButton(gridContainer,
                                               static_cast<lv_coord_t>(8 + col * 116),
                                               static_cast<lv_coord_t>(8 + row * 116),
                                               108,
                                               108,
                                               LV_RADIUS_CIRCLE,
                                               BentoUi::kSurface,
                                               BentoUi::kBorder,
                                               2,
                                               "--",
                                               BentoUi::kMuted,
                                               &jetbrains_mono_42,
                                               this,
                                               CookingEventHandler);

    plateBtns[i] = btn;
    plateLabels[i] = lv_obj_get_child(btn, nullptr);
  }

  // ---- 2. Plate Detail View ----
  detailContainer = BentoUi::MakeCard(lv_scr_act(), 0, 0, 240, 240, 0, BentoUi::kScreenBg, BentoUi::kScreenBg, 0);

  plateTitleLabel = BentoUi::MakeLabel(detailContainer, "Plate 1", BentoUi::kMuted, &jetbrains_mono_14, false);
  lv_obj_align(plateTitleLabel, detailContainer, LV_ALIGN_IN_TOP_MID, 0, 8);

  detailTimeLabel = BentoUi::MakeLabel(detailContainer, "00:00", LV_COLOR_WHITE, &jetbrains_mono_76, false);
  lv_obj_align(detailTimeLabel, detailContainer, LV_ALIGN_IN_TOP_MID, 0, 42);

  btnMinus = BentoUi::MakeLabeledButton(
    detailContainer, 8, 148, 110, 84, 14, BentoUi::kCoralBg, BentoUi::kCoral, 1, "-1m", BentoUi::kCoral, &jetbrains_mono_42, this, CookingEventHandler);

  btnPlus = BentoUi::MakeLabeledButton(
    detailContainer, 122, 148, 110, 84, 14, BentoUi::kGreenBg, BentoUi::kGreen, 1, "+1m", BentoUi::kGreen, &jetbrains_mono_42, this, CookingEventHandler);

  ShowGridView();

  if (cookingTimer.IsAnyAlerting()) {
    OnPlateAlert();
  }

  taskRefresh = lv_task_create(RefreshTaskCallback, 50, LV_TASK_PRIO_MID, this);
}

CookingTimer::~CookingTimer() {
  lv_task_del(taskRefresh);
  SilenceAlert();
  cookingTimer.AcknowledgeAllAlerts();
  lv_obj_clean(lv_scr_act());
}

void CookingTimer::SilenceAlert() {
  if (cookingTimer.IsAnyAlerting() || motorController.IsRinging()) {
    motorController.StopRinging();
    cookingTimer.SilenceVibration();
    wakeLock.Release();
  }
}

void CookingTimer::OnPlateAlert() {
  heldBtn = nullptr;
  ShowGridView();
  motorController.StartRinging();
  wakeLock.Lock();
  UpdateGridUI();
}

void CookingTimer::ShowGridView() {
  heldBtn = nullptr;
  inDetailView = false;
  UpdateGridUI();
  lv_obj_set_hidden(detailContainer, true);
  lv_obj_set_hidden(gridContainer, false);
}

void CookingTimer::ShowDetailView(uint8_t plate) {
  heldBtn = nullptr;
  selectedPlate = plate % Controllers::CookingTimerController::NumPlates;
  inDetailView = true;
  lv_label_set_text_fmt(plateTitleLabel, "Plate %u", static_cast<unsigned>(selectedPlate + 1));
  lv_obj_align(plateTitleLabel, detailContainer, LV_ALIGN_IN_TOP_MID, 0, 8);
  UpdateDetailUI(true);
  lv_obj_set_hidden(gridContainer, true);
  lv_obj_set_hidden(detailContainer, false);
}

void CookingTimer::UpdateGridUI(bool force) {
  for (uint8_t i = 0; i < Controllers::CookingTimerController::NumPlates; ++i) {
    PlateVisualMode mode = PlateVisualMode::Idle;
    uint32_t value = 0;

    if (cookingTimer.IsRunning(i)) {
      const uint32_t remSec = cookingTimer.GetRemainingSeconds(i);
      if (remSec >= 60) {
        mode = PlateVisualMode::Minutes;
        value = (remSec + 30) / 60;
      } else {
        mode = PlateVisualMode::Seconds;
        value = remSec;
      }
    } else if (cookingTimer.IsPlateAlerting(i)) {
      mode = PlateVisualMode::Alerting;
      value = 0;
    }

    if (!force && plateCache[i].mode == mode && plateCache[i].value == value) {
      continue;
    }

    if (force || plateCache[i].mode != mode) {
      switch (mode) {
        case PlateVisualMode::Minutes:
          BentoUi::StyleButton(plateBtns[i], BentoUi::kGreenBg, BentoUi::kGreen, 3, LV_RADIUS_CIRCLE);
          lv_obj_set_style_local_text_color(plateLabels[i], LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kGreen);
          break;
        case PlateVisualMode::Seconds:
          BentoUi::StyleButton(plateBtns[i], BentoUi::kCoralBg, BentoUi::kCoral, 3, LV_RADIUS_CIRCLE);
          lv_obj_set_style_local_text_color(plateLabels[i], LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kCoral);
          break;
        case PlateVisualMode::Alerting:
          BentoUi::StyleButton(plateBtns[i], LV_COLOR_MAKE(0x58, 0x10, 0x18), BentoUi::kCoral, 4, LV_RADIUS_CIRCLE);
          lv_obj_set_style_local_text_color(plateLabels[i], LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kCoral);
          break;
        case PlateVisualMode::Idle:
        case PlateVisualMode::Unknown:
        default:
          BentoUi::StyleButton(plateBtns[i], BentoUi::kSurface, BentoUi::kBorder, 2, LV_RADIUS_CIRCLE);
          lv_obj_set_style_local_text_color(plateLabels[i], LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kMuted);
          break;
      }
    }

    if (force || plateCache[i].mode != mode || plateCache[i].value != value) {
      if (mode == PlateVisualMode::Minutes || mode == PlateVisualMode::Seconds) {
        lv_label_set_text_fmt(plateLabels[i], "%lu", static_cast<unsigned long>(value));
      } else if (mode == PlateVisualMode::Alerting) {
        lv_label_set_text_static(plateLabels[i], "0");
      } else {
        lv_label_set_text_static(plateLabels[i], "--");
      }
    }

    plateCache[i] = {mode, value};
  }
}

void CookingTimer::UpdateDetailUI(bool force) {
  const uint32_t remSec = cookingTimer.GetRemainingSeconds(selectedPlate);
  PlateVisualMode mode = PlateVisualMode::Idle;
  if (remSec >= 60) {
    mode = PlateVisualMode::Minutes;
  } else if (remSec > 0 || cookingTimer.IsPlateAlerting(selectedPlate)) {
    mode = PlateVisualMode::Seconds;
  }

  if (!force && remSec == lastDetailSec && mode == lastDetailMode) {
    return;
  }

  const uint32_t mins = remSec / 60;
  const uint32_t secs = remSec % 60;
  const bool useLargeFont = (mins < 100);

  if (force || lastDetailMode == PlateVisualMode::Unknown || useLargeFont != lastDetailLargeFont) {
    lv_obj_set_style_local_text_font(detailTimeLabel,
                                     LV_LABEL_PART_MAIN,
                                     LV_STATE_DEFAULT,
                                     useLargeFont ? &jetbrains_mono_76 : &jetbrains_mono_42);
  }

  if (force || mode != lastDetailMode) {
    const lv_color_t textColor =
      (mode == PlateVisualMode::Minutes) ? BentoUi::kGreen
                                         : ((mode == PlateVisualMode::Seconds) ? BentoUi::kCoral : BentoUi::kMuted);
    lv_obj_set_style_local_text_color(detailTimeLabel, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, textColor);
  }

  if (useLargeFont) {
    lv_label_set_text_fmt(detailTimeLabel, "%02lu:%02lu", static_cast<unsigned long>(mins), static_cast<unsigned long>(secs));
    lv_obj_align(detailTimeLabel, detailContainer, LV_ALIGN_IN_TOP_MID, 0, 42);
  } else {
    lv_label_set_text_fmt(detailTimeLabel, "%lu:%02lu", static_cast<unsigned long>(mins), static_cast<unsigned long>(secs));
    lv_obj_align(detailTimeLabel, detailContainer, LV_ALIGN_IN_TOP_MID, 0, 58);
  }

  lastDetailSec = remSec;
  lastDetailMode = mode;
  lastDetailLargeFont = useLargeFont;
}

void CookingTimer::Refresh() {
  const TickType_t now = xTaskGetTickCount();

  if (cookingTimer.IsAnyAlerting() && (now - cookingTimer.GetLatestAlertTick()) > pdMS_TO_TICKS(10000)) {
    SilenceAlert();
  }

  if (inDetailView && heldBtn != nullptr) {
    const uint32_t heldMs = ((now - holdStartTick) * 1000U) / configTICK_RATE_HZ;
    const uint32_t sinceRepeatMs = ((now - lastRepeatTick) * 1000U) / configTICK_RATE_HZ;
    if (heldMs >= 400 && sinceRepeatMs >= 200) {
      lastRepeatTick = now;
      int32_t stepMin = 1;
      if (heldMs >= 3500) {
        stepMin = 5;
      } else if (heldMs >= 1800) {
        stepMin = 2;
      }
      const int32_t sign = (heldBtn == btnPlus) ? 1 : -1;
      cookingTimer.AdjustSeconds(selectedPlate, sign * stepMin * 60);
      if (heldBtn == btnMinus && !cookingTimer.IsRunning(selectedPlate)) {
        heldBtn = nullptr;
      }
    }
  }

  if (inDetailView) {
    UpdateDetailUI();
  } else {
    UpdateGridUI();
  }
}

void CookingTimer::OnButtonEvent(lv_obj_t* obj, lv_event_t event) {
  if (!inDetailView) {
    if (event == LV_EVENT_CLICKED) {
      const bool wasRinging = cookingTimer.IsAnyAlerting() || motorController.IsRinging();
      SilenceAlert();
      for (uint8_t i = 0; i < Controllers::CookingTimerController::NumPlates; ++i) {
        if (obj == plateBtns[i]) {
          const bool wasPlateAlerting = cookingTimer.IsPlateAlerting(i);
          if (wasPlateAlerting) {
            cookingTimer.ClearPlateAlert(i);
            UpdateGridUI();
            if (wasRinging) {
              return;
            }
          }
          ShowDetailView(i);
          return;
        }
      }
    }
    return;
  }

  if (obj == btnPlus || obj == btnMinus) {
    if (event == LV_EVENT_PRESSED) {
      SilenceAlert();
      const int32_t delta = (obj == btnPlus) ? 60 : -60;
      cookingTimer.AdjustSeconds(selectedPlate, delta);
      motorController.RunUiHaptic(10);
      heldBtn = obj;
      holdStartTick = xTaskGetTickCount();
      lastRepeatTick = holdStartTick;
      UpdateDetailUI();
    } else if (event == LV_EVENT_RELEASED || event == LV_EVENT_PRESS_LOST) {
      heldBtn = nullptr;
    }
  }
}

bool CookingTimer::OnButtonPushed() {
  if (inDetailView) {
    ShowGridView();
    return true;
  }
  if (cookingTimer.IsAnyAlerting() || cookingTimer.IsAnyPlateAlerting()) {
    SilenceAlert();
    cookingTimer.AcknowledgeAllAlerts();
    UpdateGridUI();
    return true;
  }
  return false;
}

bool CookingTimer::OnTouchEvent(TouchEvents event) {
  if (inDetailView) {
    if ((event == TouchEvents::SwipeRight || event == TouchEvents::SwipeDown) && heldBtn == nullptr) {
      ShowGridView();
      return true;
    }
    if (event == TouchEvents::SwipeUp || event == TouchEvents::SwipeLeft) {
      return true;
    }
  }
  return false;
}
