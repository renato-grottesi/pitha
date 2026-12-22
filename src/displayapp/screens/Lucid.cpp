#include "displayapp/screens/Lucid.h"
#include "displayapp/screens/GameMenu.h"
#include "components/motor/MotorController.h"

#include <cstdio>

using namespace Pinetime::Applications::Screens;

static_assert(sizeof(Lucid) <= 512, "Lucid screen must stay lean on FreeRTOS heap");

namespace {
  using GameMenu::DrawFilledRect;
  using GameMenu::DrawTextCenter;
  using GameMenu::kColorAmber;
  using GameMenu::kColorBg;
  using GameMenu::kColorBorder;
  using GameMenu::kColorCyan;
  using GameMenu::kColorDim;
  using GameMenu::kColorGreen;
  using GameMenu::kColorGreenBg;
  using GameMenu::kColorMuted;
  using GameMenu::kColorPanel;
  using GameMenu::kColorWhite;
  using GameMenu::PointInArea;

  constexpr lv_color_t kColorIndigo = LV_COLOR_MAKE(0x7B, 0x8F, 0xFF);
  constexpr lv_color_t kColorIndigoBg = LV_COLOR_MAKE(0x18, 0x1D, 0x38);
  constexpr lv_color_t kColorAmberBg = LV_COLOR_MAKE(0x33, 0x25, 0x06);

  // Main view hitboxes
  constexpr lv_area_t kAreaSleepBtn = {12, 40, 228, 98};
  constexpr lv_area_t kAreaDayToggle = {12, 108, 115, 178};
  constexpr lv_area_t kAreaRemToggle = {125, 108, 228, 178};
  constexpr lv_area_t kAreaTestDay = {12, 188, 84, 228};
  constexpr lv_area_t kAreaTestNgt = {92, 188, 164, 228};
  constexpr lv_area_t kAreaLogBtn = {172, 188, 228, 228};

  // Reality check hitboxes
  constexpr lv_area_t kAreaRcChecked = {14, 134, 226, 184};
  constexpr lv_area_t kAreaRcSkip = {14, 194, 226, 228};

  // Awake prompt hitboxes
  constexpr lv_area_t kAreaAwakeYes = {14, 124, 226, 176};
  constexpr lv_area_t kAreaAwakeNo = {14, 186, 226, 228};

  // Morning outcome 2x2 buttons
  constexpr lv_area_t kAreaOutLucid = {12, 150, 116, 188};
  constexpr lv_area_t kAreaOutDreamt = {124, 150, 228, 188};
  constexpr lv_area_t kAreaOutWoke = {12, 194, 116, 232};
  constexpr lv_area_t kAreaOutNone = {124, 194, 228, 232};

  // Log view hitbox
  constexpr lv_area_t kAreaLogBack = {14, 200, 226, 232};

  constexpr const char* kOutcomeShort[4] = {"NONE", "WOKE", "DRMT", "LUCD"};

  lv_design_res_t DesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* screen = static_cast<Lucid*>(obj->user_data);
    if (screen != nullptr) {
      return screen->OnDesign(clipArea, mode);
    }
    return LV_DESIGN_RES_OK;
  }

  void EventCallback(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<Lucid*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }
}

Lucid::Lucid(Controllers::LucidController& lucidController, Controllers::MotorController& motorController)
  : lucid {lucidController}, motor {motorController} {
  canvasObj = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_pos(canvasObj, 0, 0);
  lv_obj_set_size(canvasObj, 240, 240);
  lv_obj_set_click(canvasObj, true);
  canvasObj->user_data = this;
  lv_obj_set_design_cb(canvasObj, DesignCallback);
  lv_obj_set_event_cb(canvasObj, EventCallback);

  SyncFromPrompt();
  lastSleeping = lucid.IsSleeping();
  lastSleepMin = lucid.GetSleepMinutes();
  lv_obj_invalidate(canvasObj);

  taskRefresh = lv_task_create(RefreshTaskCallback, 1000, LV_TASK_PRIO_LOW, this);
}

Lucid::~Lucid() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void Lucid::SyncFromPrompt() {
  switch (lucid.GetPendingPrompt()) {
    case Controllers::LucidController::Prompt::RealityCheck:
      SetView(View::RealityCheck);
      break;
    case Controllers::LucidController::Prompt::AwakeCheck:
      SetView(View::AwakeCheck);
      break;
    case Controllers::LucidController::Prompt::MorningSummary:
      SetView(View::MorningSummary);
      break;
    default:
      SetView(View::Main);
      break;
  }
}

void Lucid::SetView(View v) {
  currentView = v;
  if (v == View::Log) {
    LoadLogEntries();
  }
  if (canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

void Lucid::LoadLogEntries() {
  recentCount = static_cast<uint8_t>(lucid.LoadRecentNights(recentNights.data(), recentNights.size()));
}

void Lucid::Refresh() {
  const bool sleeping = lucid.IsSleeping();
  const uint16_t sMin = lucid.GetSleepMinutes();
  if (currentView == View::Main && (sleeping != lastSleeping || (sleeping && sMin != lastSleepMin))) {
    lastSleeping = sleeping;
    lastSleepMin = sMin;
    lv_obj_invalidate(canvasObj);
  }
}

bool Lucid::OnButtonPushed() {
  if (currentView == View::Log) {
    SetView(View::Main);
    return true;
  }
  return false;
}

void Lucid::OnEvent(lv_obj_t*, lv_event_t event) {
  if (event != LV_EVENT_CLICKED) {
    return;
  }
  lv_indev_t* indev = lv_indev_get_act();
  if (indev == nullptr) {
    return;
  }
  lv_point_t pt {};
  lv_indev_get_point(indev, &pt);
  HandleTap(pt.x, pt.y);
}

void Lucid::HandleTap(lv_coord_t x, lv_coord_t y) {
  switch (currentView) {
    case View::Main:
      if (PointInArea(kAreaSleepBtn, x, y)) {
        if (lucid.IsSleeping()) {
          lucid.WakeUp(motor, true);
          SetView(View::MorningSummary);
        } else {
          lucid.StartSleep(motor, true);
          lastSleeping = true;
          lastSleepMin = 0;
          lv_obj_invalidate(canvasObj);
        }
      } else if (PointInArea(kAreaDayToggle, x, y)) {
        motor.RunUiHaptic(10);
        lucid.ToggleDayChecks(true);
        lv_obj_invalidate(canvasObj);
      } else if (PointInArea(kAreaRemToggle, x, y)) {
        motor.RunUiHaptic(10);
        lucid.ToggleRemCue(true);
        lv_obj_invalidate(canvasObj);
      } else if (PointInArea(kAreaTestDay, x, y)) {
        lucid.PlayTestCue(false, motor);
      } else if (PointInArea(kAreaTestNgt, x, y)) {
        lucid.PlayTestCue(true, motor);
      } else if (PointInArea(kAreaLogBtn, x, y)) {
        motor.RunUiHaptic(10);
        SetView(View::Log);
      }
      break;

    case View::RealityCheck:
      if (PointInArea(kAreaRcChecked, x, y)) {
        motor.RunUiHaptic(14);
        lucid.ConfirmRealityCheck(true);
        SetView(View::Main);
      } else if (PointInArea(kAreaRcSkip, x, y)) {
        lucid.DismissPrompt();
        SetView(View::Main);
      }
      break;

    case View::AwakeCheck:
      if (PointInArea(kAreaAwakeYes, x, y)) {
        lucid.WakeUp(motor, true);
        SetView(View::MorningSummary);
      } else if (PointInArea(kAreaAwakeNo, x, y)) {
        lucid.SnoozeAwakePrompt();
        SetView(View::Main);
      }
      break;

    case View::MorningSummary: {
      using Outcome = Controllers::LucidController::Outcome;
      if (PointInArea(kAreaOutLucid, x, y)) {
        motor.RunUiHaptic(22);
        lucid.RecordOutcome(Outcome::Lucid, true);
        SetView(View::Main);
      } else if (PointInArea(kAreaOutDreamt, x, y)) {
        motor.RunUiHaptic(16);
        lucid.RecordOutcome(Outcome::Dreamt, true);
        SetView(View::Main);
      } else if (PointInArea(kAreaOutWoke, x, y)) {
        motor.RunUiHaptic(12);
        lucid.RecordOutcome(Outcome::Woke, true);
        SetView(View::Main);
      } else if (PointInArea(kAreaOutNone, x, y)) {
        motor.RunUiHaptic(12);
        lucid.RecordOutcome(Outcome::None, true);
        SetView(View::Main);
      }
      break;
    }

    case View::Log:
      if (PointInArea(kAreaLogBack, x, y)) {
        motor.RunUiHaptic(10);
        SetView(View::Main);
      }
      break;
  }
}

lv_design_res_t Lucid::OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode) {
  if (mode == LV_DESIGN_COVER_CHK) {
    return LV_DESIGN_RES_COVER;
  }
  if (mode != LV_DESIGN_DRAW_MAIN || clipArea == nullptr) {
    return LV_DESIGN_RES_OK;
  }

  DrawFilledRect({0, 0, 239, 239}, clipArea, kColorBg, 0);

  switch (currentView) {
    case View::Main:
      DrawMain(clipArea);
      break;
    case View::RealityCheck:
      DrawRealityCheck(clipArea);
      break;
    case View::AwakeCheck:
      DrawAwakeCheck(clipArea);
      break;
    case View::MorningSummary:
      DrawMorningSummary(clipArea);
      break;
    case View::Log:
      DrawLog(clipArea);
      break;
  }
  return LV_DESIGN_RES_OK;
}

void Lucid::DrawMain(const lv_area_t* clipArea) {
  const auto& st = lucid.GetStats();
  const bool sleeping = lucid.IsSleeping();

  char hdr[20];
  std::snprintf(hdr, sizeof(hdr), "%s LUCID", Symbols::moon);
  DrawTextCenter({10, 6, 175, 32}, clipArea, &jetbrains_mono_bold_20, kColorIndigo, hdr);

  char streak[10];
  std::snprintf(streak, sizeof(streak), "%ud", static_cast<unsigned>(lucid.GetEffectiveStreak()));
  DrawFilledRect({178, 8, 228, 30}, clipArea, kColorPanel, 8, 1, kColorBorder);
  DrawTextCenter({178, 8, 228, 30}, clipArea, &jetbrains_mono_14, kColorCyan, streak);

  if (sleeping) {
    const uint16_t sMin = lucid.GetSleepMinutes();
    DrawFilledRect(kAreaSleepBtn, clipArea, kColorAmberBg, 12, 2, kColorAmber);
    DrawTextCenter({14, 46, 226, 74}, clipArea, &jetbrains_mono_bold_20, kColorAmber, "I'M AWAKE");
    char sub[28];
    std::snprintf(sub, sizeof(sub), "Slept %uh %02um | Quiet", sMin / 60U, sMin % 60U);
    DrawTextCenter({14, 74, 226, 94}, clipArea, &jetbrains_mono_14, kColorWhite, sub);
  } else {
    DrawFilledRect(kAreaSleepBtn, clipArea, kColorIndigoBg, 12, 2, kColorIndigo);
    DrawTextCenter({14, 46, 226, 74}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "SLEEP NOW");
    DrawTextCenter({14, 74, 226, 94}, clipArea, &jetbrains_mono_14, kColorCyan, "Quiet alerts | REM 6h+");
  }

  // DAY CHECK card
  const bool dayOn = lucid.IsDayEnabled();
  DrawFilledRect(kAreaDayToggle, clipArea, dayOn ? kColorGreenBg : kColorPanel, 10, dayOn ? 2 : 1, dayOn ? kColorGreen : kColorBorder);
  DrawTextCenter({12, 114, 115, 134}, clipArea, &jetbrains_mono_14, dayOn ? kColorGreen : kColorMuted, "DAY CHECK");
  DrawTextCenter({12, 134, 115, 156}, clipArea, &jetbrains_mono_bold_20, dayOn ? kColorWhite : kColorDim, dayOn ? "ON" : "OFF");
  char daySub[16];
  std::snprintf(daySub, sizeof(daySub), "%02u-%02u | %u", st.dayStartHour, st.dayEndHour, st.dayChecksToday);
  DrawTextCenter({12, 158, 115, 174}, clipArea, &jetbrains_mono_14, kColorMuted, daySub);

  // REM CUE card
  const bool remOn = lucid.IsRemEnabled();
  DrawFilledRect(kAreaRemToggle, clipArea, remOn ? kColorIndigoBg : kColorPanel, 10, remOn ? 2 : 1, remOn ? kColorIndigo : kColorBorder);
  DrawTextCenter({125, 114, 228, 134}, clipArea, &jetbrains_mono_14, remOn ? kColorIndigo : kColorMuted, "REM CUE");
  DrawTextCenter({125, 134, 228, 156}, clipArea, &jetbrains_mono_bold_20, remOn ? kColorWhite : kColorDim, remOn ? "ON" : "OFF");
  char remSub[16];
  std::snprintf(remSub, sizeof(remSub), "6h+ | %ums", st.nightPulseMs);
  DrawTextCenter({125, 158, 228, 174}, clipArea, &jetbrains_mono_14, kColorMuted, remSub);

  // Bottom actions
  DrawFilledRect(kAreaTestDay, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter(kAreaTestDay, clipArea, &jetbrains_mono_14, kColorCyan, "TST DAY");

  DrawFilledRect(kAreaTestNgt, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter(kAreaTestNgt, clipArea, &jetbrains_mono_14, kColorIndigo, "TST NGT");

  DrawFilledRect(kAreaLogBtn, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter(kAreaLogBtn, clipArea, &jetbrains_mono_14, kColorWhite, "LOG");
}

void Lucid::DrawRealityCheck(const lv_area_t* clipArea) {
  DrawTextCenter({10, 18, 230, 44}, clipArea, &jetbrains_mono_bold_20, kColorIndigo, Symbols::moon);
  DrawTextCenter({10, 48, 230, 76}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "AM I DREAMING?");
  DrawTextCenter({10, 82, 230, 102}, clipArea, &jetbrains_mono_14, kColorCyan, "Pinch nose & try");
  DrawTextCenter({10, 102, 230, 122}, clipArea, &jetbrains_mono_14, kColorCyan, "to breathe!");

  DrawFilledRect(kAreaRcChecked, clipArea, kColorGreenBg, 12, 2, kColorGreen);
  DrawTextCenter(kAreaRcChecked, clipArea, &jetbrains_mono_bold_20, kColorGreen, "CHECKED");

  DrawFilledRect(kAreaRcSkip, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter(kAreaRcSkip, clipArea, &jetbrains_mono_14, kColorMuted, "SKIP");
}

void Lucid::DrawAwakeCheck(const lv_area_t* clipArea) {
  DrawTextCenter({10, 18, 230, 44}, clipArea, &jetbrains_mono_bold_20, kColorAmber, Symbols::moon);
  DrawTextCenter({10, 50, 230, 78}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "ARE YOU AWAKE?");
  char buf[24];
  const uint16_t sMin = lucid.GetSleepMinutes();
  std::snprintf(buf, sizeof(buf), "Slept %uh %02um", sMin / 60U, sMin % 60U);
  DrawTextCenter({10, 86, 230, 108}, clipArea, &jetbrains_mono_14, kColorMuted, buf);

  DrawFilledRect(kAreaAwakeYes, clipArea, kColorGreenBg, 12, 2, kColorGreen);
  DrawTextCenter(kAreaAwakeYes, clipArea, &jetbrains_mono_bold_20, kColorGreen, "YES, AWAKE");

  DrawFilledRect(kAreaAwakeNo, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter(kAreaAwakeNo, clipArea, &jetbrains_mono_14, kColorMuted, "STILL SLEEPING");
}

void Lucid::DrawMorningSummary(const lv_area_t* clipArea) {
  const auto& sum = lucid.GetSummary();
  DrawTextCenter({10, 6, 230, 30}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "GOOD MORNING");

  DrawFilledRect({10, 34, 230, 124}, clipArea, kColorPanel, 10, 1, kColorIndigo);
  char line[32];
  std::snprintf(line, sizeof(line), "Sleep %uh %02um | Cues: %u", sum.sleepMinutes / 60U, sum.sleepMinutes % 60U, sum.cuesFired);
  DrawTextCenter({12, 40, 228, 58}, clipArea, &jetbrains_mono_14, kColorCyan, line);

  if (sum.avgHr > 0) {
    std::snprintf(line, sizeof(line), "D:%u A:%u M:%u bpm", sum.deepMinHr, sum.avgHr, sum.maxHr);
    DrawTextCenter({12, 61, 228, 79}, clipArea, &jetbrains_mono_14, kColorWhite, line);
  } else {
    DrawTextCenter({12, 61, 228, 79}, clipArea, &jetbrains_mono_14, kColorMuted, "HR: insufficient data");
  }

  if (sum.hrSpikeCount > 0 || sum.hrDipCount > 0) {
    std::snprintf(line, sizeof(line), "Spikes:%u Dips:%u", sum.hrSpikeCount, sum.hrDipCount);
    DrawTextCenter({12, 82, 228, 100}, clipArea, &jetbrains_mono_14, kColorAmber, line);
  } else if (sum.cueAborted) {
    DrawTextCenter({12, 82, 228, 100}, clipArea, &jetbrains_mono_14, kColorAmber, "Cue aborted on move");
  } else {
    DrawTextCenter({12, 82, 228, 100}, clipArea, &jetbrains_mono_14, kColorGreen, "HR calm & steady");
  }
  DrawTextCenter({12, 103, 228, 119}, clipArea, &jetbrains_mono_14, kColorDim, "Non-medical wrist est.");

  DrawTextCenter({10, 129, 230, 146}, clipArea, &jetbrains_mono_14, kColorMuted, "Got cue in dream?");

  DrawFilledRect(kAreaOutLucid, clipArea, kColorGreenBg, 9, 2, kColorGreen);
  DrawTextCenter(kAreaOutLucid, clipArea, &jetbrains_mono_14, kColorGreen, "LUCID!");

  DrawFilledRect(kAreaOutDreamt, clipArea, kColorIndigoBg, 9, 1, kColorIndigo);
  DrawTextCenter(kAreaOutDreamt, clipArea, &jetbrains_mono_14, kColorIndigo, "DREAMT");

  DrawFilledRect(kAreaOutWoke, clipArea, kColorAmberBg, 9, 1, kColorAmber);
  DrawTextCenter(kAreaOutWoke, clipArea, &jetbrains_mono_14, kColorAmber, "WOKE ME");

  DrawFilledRect(kAreaOutNone, clipArea, kColorPanel, 9, 1, kColorBorder);
  DrawTextCenter(kAreaOutNone, clipArea, &jetbrains_mono_14, kColorMuted, "NONE");
}

void Lucid::DrawLog(const lv_area_t* clipArea) {
  const auto& st = lucid.GetStats();
  DrawTextCenter({10, 6, 230, 30}, clipArea, &jetbrains_mono_bold_20, kColorIndigo, "DREAM LOG");

  char bar[32];
  std::snprintf(bar, sizeof(bar), "L:%u N:%u | %ums | 96d", st.totalLucid, st.totalNights, st.nightPulseMs);
  DrawFilledRect({10, 34, 230, 56}, clipArea, kColorPanel, 7, 1, kColorBorder);
  DrawTextCenter({10, 34, 230, 56}, clipArea, &jetbrains_mono_14, kColorCyan, bar);

  if (recentCount == 0) {
    DrawTextCenter({12, 100, 228, 140}, clipArea, &jetbrains_mono_14, kColorDim, "No nights logged yet");
  } else {
    for (uint8_t i = 0; i < recentCount; ++i) {
      const auto& r = recentNights[i];
      const lv_coord_t y1 = static_cast<lv_coord_t>(64 + i * 26);
      const lv_coord_t y2 = static_cast<lv_coord_t>(y1 + 22);
      DrawFilledRect({10, y1, 230, y2}, clipArea, (i % 2) == 0 ? kColorPanel : kColorBg, 5);
      char row[32];
      std::snprintf(row,
                    sizeof(row),
                    "%02u/%02u %uh%02u C%u %s",
                    r.month,
                    r.day,
                    r.sleepMinutes / 60U,
                    r.sleepMinutes % 60U,
                    r.cuesFired,
                    kOutcomeShort[r.outcome & 3U]);
      const lv_color_t col = (r.outcome == 3) ? kColorGreen : ((r.outcome == 2) ? kColorIndigo : kColorWhite);
      DrawTextCenter({12, y1, 228, y2}, clipArea, &jetbrains_mono_14, col, row);
    }
  }

  DrawFilledRect(kAreaLogBack, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter(kAreaLogBack, clipArea, &jetbrains_mono_14, kColorWhite, "BACK");
}
