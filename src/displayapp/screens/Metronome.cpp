#include "displayapp/screens/Metronome.h"
#include "displayapp/screens/Symbols.h"
#include "displayapp/screens/BentoUi.h"

using namespace Pinetime::Applications::Screens;

namespace {
  void eventHandler(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<Metronome*>(obj->user_data);
    screen->OnEvent(obj, event);
  }

  lv_obj_t* createLabel(const char* name, lv_obj_t* reference, lv_align_t align, lv_font_t* font, uint8_t x, uint8_t y) {
    lv_obj_t* label = BentoUi::MakeLabel(lv_scr_act(), name, BentoUi::kMuted, font, false);
    lv_obj_align(label, reference, align, x, y);
    return label;
  }
}

Metronome::Metronome(Controllers::MotorController& motorController, System::SystemTask& systemTask)
  : motorController {motorController}, wakeLock(systemTask) {

  BentoUi::SetScreenBg();
  bpmArc = lv_arc_create(lv_scr_act(), nullptr);
  bpmArc->user_data = this;
  lv_obj_set_event_cb(bpmArc, eventHandler);
  lv_arc_set_bg_angles(bpmArc, 0, 270);
  lv_arc_set_rotation(bpmArc, 135);
  lv_arc_set_range(bpmArc, 40, 220);
  lv_arc_set_value(bpmArc, bpm);
  lv_obj_set_size(bpmArc, 210, 210);
  lv_arc_set_adjustable(bpmArc, true);
  lv_obj_align(bpmArc, lv_scr_act(), LV_ALIGN_IN_TOP_MID, 0, 0);
  BentoUi::StyleArc(bpmArc, BentoUi::kSurface, BentoUi::kAmber, 12);

  bpmValue = createLabel("120", bpmArc, LV_ALIGN_IN_TOP_MID, &jetbrains_mono_76, 0, 55);
  createLabel("bpm", bpmValue, LV_ALIGN_OUT_BOTTOM_MID, &jetbrains_mono_bold_20, 0, 0);

  bpmTap = lv_btn_create(lv_scr_act(), nullptr);
  bpmTap->user_data = this;
  lv_obj_set_event_cb(bpmTap, eventHandler);
  lv_obj_set_style_local_bg_opa(bpmTap, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, LV_OPA_TRANSP);
  lv_obj_set_height(bpmTap, 80);
  lv_obj_align(bpmTap, bpmValue, LV_ALIGN_IN_TOP_MID, 0, 0);

  bpbBtn = BentoUi::MakeLabeledButton(
    lv_scr_act(), 4, 188, 112, 48, 12, BentoUi::kSurface, BentoUi::kBorder, 1, "4 bpb", LV_COLOR_WHITE, &jetbrains_mono_bold_20, this, eventHandler);
  currentBpbText = lv_obj_get_child(bpbBtn, nullptr);
  lv_label_set_text_fmt(currentBpbText, "%d bpb", bpb);
  lv_obj_align(currentBpbText, bpbBtn, LV_ALIGN_CENTER, 0, 0);

  playPause = BentoUi::MakeLabeledButton(
    lv_scr_act(), 124, 188, 112, 48, 12, BentoUi::kGreenBg, BentoUi::kGreen, 1, Symbols::play, BentoUi::kGreen, &jetbrains_mono_bold_20, this, eventHandler);
  lblPlayPause = lv_obj_get_child(playPause, nullptr);

  taskRefresh = lv_task_create(RefreshTaskCallback, LV_DISP_DEF_REFR_PERIOD, LV_TASK_PRIO_MID, this);
}

Metronome::~Metronome() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void Metronome::Refresh() {
  if (metronomeStarted) {
    if (xTaskGetTickCount() - startTime > 60u * configTICK_RATE_HZ / static_cast<uint16_t>(bpm)) {
      startTime += 60 * configTICK_RATE_HZ / bpm;
      counter--;
      if (counter == 0) {
        counter = bpb;
        motorController.RunForDuration(90);
      } else {
        motorController.RunForDuration(30);
      }
    }
  }
}

void Metronome::OnEvent(lv_obj_t* obj, lv_event_t event) {
  switch (event) {
    case LV_EVENT_VALUE_CHANGED: {
      if (obj == bpmArc) {
        bpm = lv_arc_get_value(bpmArc);
        lv_label_set_text_fmt(bpmValue, "%03d", bpm);
      }
      break;
    }
    case LV_EVENT_PRESSED: {
      if (obj == bpmTap) {
        TickType_t delta = xTaskGetTickCount() - tappedTime;
        if (tappedTime != 0 && delta < configTICK_RATE_HZ * 3) {
          bpm = configTICK_RATE_HZ * 60 / delta;
          lv_arc_set_value(bpmArc, bpm);
          lv_label_set_text_fmt(bpmValue, "%03d", bpm);
        }
        tappedTime = xTaskGetTickCount();
        allowExit = true;
      }
      break;
    }
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
      if (obj == bpmTap) {
        allowExit = false;
      }
      break;
    case LV_EVENT_CLICKED: {
      if (obj == bpbBtn) {
        bpb = (bpb >= 7) ? 3 : static_cast<uint8_t>(bpb + 1);
        lv_label_set_text_fmt(currentBpbText, "%d bpb", bpb);
        lv_obj_realign(currentBpbText);
      } else if (obj == playPause) {
        metronomeStarted = !metronomeStarted;
        if (metronomeStarted) {
          lv_label_set_text_static(lblPlayPause, Symbols::pause);
          BentoUi::StyleButton(playPause, BentoUi::kAmberBg, BentoUi::kAmber, 1, 12);
          lv_obj_set_style_local_text_color(lblPlayPause, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kAmber);
          wakeLock.Lock();
          startTime = xTaskGetTickCount();
          counter = 1;
        } else {
          lv_label_set_text_static(lblPlayPause, Symbols::play);
          BentoUi::StyleButton(playPause, BentoUi::kGreenBg, BentoUi::kGreen, 1, 12);
          lv_obj_set_style_local_text_color(lblPlayPause, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kGreen);
          wakeLock.Release();
        }
      }
      break;
    }
    default:
      break;
  }
}

bool Metronome::OnTouchEvent(TouchEvents event) {
  if (event == TouchEvents::SwipeDown && allowExit) {
    running = false;
  }
  return true;
}
