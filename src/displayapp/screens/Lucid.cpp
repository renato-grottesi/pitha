#include "displayapp/screens/Lucid.h"
#include "displayapp/DisplayApp.h"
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

  // Main view hitboxes (3 buttons + summary footer)
  constexpr lv_area_t kAreaSleepBtn = {12, 42, 228, 108};
  constexpr lv_area_t kAreaChecksBtn = {12, 120, 115, 190};
  constexpr lv_area_t kAreaLogsBtn = {125, 120, 228, 190};

  // Checks view hitboxes (4 buttons + back)
  constexpr lv_area_t kAreaDayToggle = {12, 42, 115, 118};
  constexpr lv_area_t kAreaRemToggle = {125, 42, 228, 118};
  constexpr lv_area_t kAreaTestDay = {12, 128, 115, 186};
  constexpr lv_area_t kAreaTestNgt = {125, 128, 228, 186};
  constexpr lv_area_t kAreaSubBack = {12, 198, 228, 230};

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

  // Morning conditions 4x2 toggle pills + DONE
  constexpr const char* kConditionNames[8] = {
    "Refreshed",
    "Sleepy",
    "Tired",
    "Sick",
    "Drunk",
    "Heavy Ex.",
    "Late Work",
    "Stressed",
  };
  constexpr lv_area_t kAreaCondDone = {12, 200, 228, 234};

  lv_area_t ConditionArea(uint8_t idx) {
    const lv_coord_t x1 = static_cast<lv_coord_t>((idx & 1U) == 0U ? 10 : 124);
    const lv_coord_t y1 = static_cast<lv_coord_t>(48 + (idx / 2U) * 37);
    return {x1, y1, static_cast<lv_coord_t>(x1 + 106), static_cast<lv_coord_t>(y1 + 31)};
  }

  // Logs table columns: DATE | LEN | CUE | STAT | AVG | DV%
  struct TableCol {
    lv_coord_t x1;
    lv_coord_t x2;
    const char* label;
  };
  constexpr TableCol kLogCols[6] = {
    {6, 53, "DATE"},
    {54, 93, "LEN"},
    {94, 125, "CUE"},
    {126, 169, "STAT"},
    {170, 201, "AVG"},
    {202, 234, "DV%"},
  };

  // Good Morning HR table columns: MIN | AVG | MAX | SPIKES | DIPS
  constexpr TableCol kMorningCols[5] = {
    {6, 44, "MIN"},
    {45, 83, "AVG"},
    {84, 122, "MAX"},
    {123, 184, "SPIKES"},
    {185, 234, "DIPS"},
  };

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

Lucid::Lucid(DisplayApp* app, Controllers::LucidController& lucidController, Controllers::MotorController& motorController)
  : app {app}, lucid {lucidController}, motor {motorController} {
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
    case Controllers::LucidController::Prompt::Conditions:
      SetView(View::Conditions);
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
  recentDvPct.fill(-128);
  recentCount = static_cast<uint8_t>(lucid.LoadRecentNights(recentNights.data(), recentNights.size(), recentDvPct.data()));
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
  if (currentView == View::Conditions) {
    lucid.RecordConditions(selectedConditions, true);
    app->StartApp(Apps::Clock, DisplayApp::FullRefreshDirections::Down);
    running = false;
    return true;
  }
  if (currentView == View::Log || currentView == View::Checks) {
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
      } else if (PointInArea(kAreaChecksBtn, x, y)) {
        motor.RunUiHaptic(10);
        SetView(View::Checks);
      } else if (PointInArea(kAreaLogsBtn, x, y)) {
        motor.RunUiHaptic(10);
        SetView(View::Log);
      }
      break;

    case View::Checks:
      if (PointInArea(kAreaDayToggle, x, y)) {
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
      } else if (PointInArea(kAreaSubBack, x, y)) {
        motor.RunUiHaptic(10);
        SetView(View::Main);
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
        selectedConditions = 0;
        SetView(View::Conditions);
      } else if (PointInArea(kAreaOutDreamt, x, y)) {
        motor.RunUiHaptic(16);
        lucid.RecordOutcome(Outcome::Dreamt, true);
        selectedConditions = 0;
        SetView(View::Conditions);
      } else if (PointInArea(kAreaOutWoke, x, y)) {
        motor.RunUiHaptic(12);
        lucid.RecordOutcome(Outcome::Woke, true);
        selectedConditions = 0;
        SetView(View::Conditions);
      } else if (PointInArea(kAreaOutNone, x, y)) {
        motor.RunUiHaptic(12);
        lucid.RecordOutcome(Outcome::None, true);
        selectedConditions = 0;
        SetView(View::Conditions);
      }
      break;
    }

    case View::Conditions:
      if (PointInArea(kAreaCondDone, x, y)) {
        motor.RunUiHaptic(18);
        lucid.RecordConditions(selectedConditions, true);
        app->StartApp(Apps::Clock, DisplayApp::FullRefreshDirections::Down);
        running = false;
        return;
      }
      for (uint8_t i = 0; i < 8; ++i) {
        if (PointInArea(ConditionArea(i), x, y)) {
          selectedConditions ^= static_cast<uint8_t>(1U << i);
          motor.RunUiHaptic(10);
          lv_obj_invalidate(canvasObj);
          return;
        }
      }
      break;

    case View::Log:
      if (PointInArea(kAreaSubBack, x, y)) {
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
    case View::Checks:
      DrawChecks(clipArea);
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
    case View::Conditions:
      DrawConditions(clipArea);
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
  DrawTextCenter({10, 6, 172, 34}, clipArea, &jetbrains_mono_bold_20, kColorIndigo, hdr);

  char streak[10];
  std::snprintf(streak, sizeof(streak), "%ud", static_cast<unsigned>(lucid.GetEffectiveStreak()));
  DrawFilledRect({176, 8, 228, 30}, clipArea, kColorPanel, 8, 1, kColorBorder);
  DrawTextCenter({176, 8, 228, 30}, clipArea, &jetbrains_mono_14, kColorCyan, streak);

  if (sleeping) {
    const uint16_t sMin = lucid.GetSleepMinutes();
    DrawFilledRect(kAreaSleepBtn, clipArea, kColorAmberBg, 12, 2, kColorAmber);
    DrawTextCenter({14, 50, 226, 80}, clipArea, &jetbrains_mono_bold_20, kColorAmber, "I'M AWAKE");
    char sub[28];
    std::snprintf(sub, sizeof(sub), "Slept %uh %02um | Quiet", sMin / 60U, sMin % 60U);
    DrawTextCenter({14, 80, 226, 102}, clipArea, &jetbrains_mono_14, kColorWhite, sub);
  } else {
    DrawFilledRect(kAreaSleepBtn, clipArea, kColorIndigoBg, 12, 2, kColorIndigo);
    DrawTextCenter({14, 50, 226, 80}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "SLEEP NOW");
    DrawTextCenter({14, 80, 226, 102}, clipArea, &jetbrains_mono_14, kColorCyan, "Quiet alerts | REM 6h+");
  }

  // CHECKS button
  DrawFilledRect(kAreaChecksBtn, clipArea, kColorPanel, 12, 1, kColorCyan);
  DrawTextCenter({12, 130, 115, 160}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "CHECKS");
  char chkSub[16];
  std::snprintf(chkSub, sizeof(chkSub), "D:%s R:%s", lucid.IsDayEnabled() ? "ON" : "OF", lucid.IsRemEnabled() ? "ON" : "OF");
  DrawTextCenter({12, 162, 115, 182}, clipArea, &jetbrains_mono_14, kColorCyan, chkSub);

  // LOGS button
  DrawFilledRect(kAreaLogsBtn, clipArea, kColorPanel, 12, 1, kColorIndigo);
  DrawTextCenter({125, 130, 228, 160}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "LOGS");
  char logSub[16];
  std::snprintf(logSub, sizeof(logSub), "%u %s", st.totalNights, st.totalNights == 1 ? "night" : "nights");
  DrawTextCenter({125, 162, 228, 182}, clipArea, &jetbrains_mono_14, kColorIndigo, logSub);

  // Short summary footer
  char summary[28];
  std::snprintf(summary, sizeof(summary), "L:%u  N:%u  |  %ums", st.totalLucid, st.totalNights, st.nightPulseMs);
  DrawFilledRect({12, 200, 228, 228}, clipArea, kColorPanel, 8, 1, kColorBorder);
  DrawTextCenter({12, 200, 228, 228}, clipArea, &jetbrains_mono_14, kColorMuted, summary);
}

void Lucid::DrawChecks(const lv_area_t* clipArea) {
  const auto& st = lucid.GetStats();
  DrawTextCenter({10, 6, 230, 32}, clipArea, &jetbrains_mono_bold_20, kColorCyan, "CHECKS");

  // DAILY CHECK toggle
  const bool dayOn = lucid.IsDayEnabled();
  DrawFilledRect(kAreaDayToggle, clipArea, dayOn ? kColorGreenBg : kColorPanel, 10, dayOn ? 2 : 1, dayOn ? kColorGreen : kColorBorder);
  DrawTextCenter({12, 48, 115, 68}, clipArea, &jetbrains_mono_14, dayOn ? kColorGreen : kColorMuted, "DAILY");
  DrawTextCenter({12, 68, 115, 94}, clipArea, &jetbrains_mono_bold_20, dayOn ? kColorWhite : kColorDim, dayOn ? "ON" : "OFF");
  char daySub[16];
  std::snprintf(daySub, sizeof(daySub), "%02u-%02u | %u", st.dayStartHour, st.dayEndHour, st.dayChecksToday);
  DrawTextCenter({12, 95, 115, 113}, clipArea, &jetbrains_mono_14, kColorMuted, daySub);

  // REM CUE toggle
  const bool remOn = lucid.IsRemEnabled();
  DrawFilledRect(kAreaRemToggle, clipArea, remOn ? kColorIndigoBg : kColorPanel, 10, remOn ? 2 : 1, remOn ? kColorIndigo : kColorBorder);
  DrawTextCenter({125, 48, 228, 68}, clipArea, &jetbrains_mono_14, remOn ? kColorIndigo : kColorMuted, "REM CUE");
  DrawTextCenter({125, 68, 228, 94}, clipArea, &jetbrains_mono_bold_20, remOn ? kColorWhite : kColorDim, remOn ? "ON" : "OFF");
  char remSub[16];
  std::snprintf(remSub, sizeof(remSub), "6h+ | %ums", st.nightPulseMs);
  DrawTextCenter({125, 95, 228, 113}, clipArea, &jetbrains_mono_14, kColorMuted, remSub);

  // TEST DAY / TEST NIGHT
  DrawFilledRect(kAreaTestDay, clipArea, kColorPanel, 10, 1, kColorCyan);
  DrawTextCenter({12, 134, 115, 158}, clipArea, &jetbrains_mono_14, kColorCyan, "TEST");
  DrawTextCenter({12, 156, 115, 180}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "DAY");

  DrawFilledRect(kAreaTestNgt, clipArea, kColorPanel, 10, 1, kColorIndigo);
  DrawTextCenter({125, 134, 228, 158}, clipArea, &jetbrains_mono_14, kColorIndigo, "TEST");
  DrawTextCenter({125, 156, 228, 180}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "NIGHT");

  DrawFilledRect(kAreaSubBack, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter(kAreaSubBack, clipArea, &jetbrains_mono_14, kColorWhite, "BACK");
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

  char line[32];
  std::snprintf(line, sizeof(line), "Sleep %uh %02um | Cues: %u", sum.sleepMinutes / 60U, sum.sleepMinutes % 60U, sum.cuesFired);
  DrawTextCenter({10, 33, 230, 51}, clipArea, &jetbrains_mono_14, kColorCyan, line);

  // Single-row HR table: MIN | AVG | MAX | SPIKES | DIPS
  DrawFilledRect({4, 58, 236, 118}, clipArea, kColorPanel, 10, 1, kColorIndigo);
  for (const auto& c : kMorningCols) {
    DrawTextCenter({c.x1, 63, c.x2, 85}, clipArea, &jetbrains_mono_14, kColorCyan, c.label);
  }
  DrawFilledRect({10, 88, 230, 88}, clipArea, kColorBorder, 0);

  if (sum.avgHr > 0) {
    const uint8_t vals[5] = {sum.deepMinHr, sum.avgHr, sum.maxHr, sum.hrSpikeCount, sum.hrDipCount};
    char cell[8];
    for (int i = 0; i < 5; ++i) {
      std::snprintf(cell, sizeof(cell), "%u", vals[i]);
      const lv_color_t col = (i >= 3 && vals[i] > 0) ? kColorAmber : kColorWhite;
      DrawTextCenter({kMorningCols[i].x1, 91, kMorningCols[i].x2, 114}, clipArea, &jetbrains_mono_14, col, cell);
    }
  } else {
    for (const auto& c : kMorningCols) {
      DrawTextCenter({c.x1, 91, c.x2, 114}, clipArea, &jetbrains_mono_14, kColorMuted, "--");
    }
  }

  DrawTextCenter({10, 128, 230, 146}, clipArea, &jetbrains_mono_14, kColorMuted, "Got cue in dream?");

  DrawFilledRect(kAreaOutLucid, clipArea, kColorGreenBg, 9, 2, kColorGreen);
  DrawTextCenter(kAreaOutLucid, clipArea, &jetbrains_mono_14, kColorGreen, "LUCID!");

  DrawFilledRect(kAreaOutDreamt, clipArea, kColorIndigoBg, 9, 1, kColorIndigo);
  DrawTextCenter(kAreaOutDreamt, clipArea, &jetbrains_mono_14, kColorIndigo, "DREAMT");

  DrawFilledRect(kAreaOutWoke, clipArea, kColorAmberBg, 9, 1, kColorAmber);
  DrawTextCenter(kAreaOutWoke, clipArea, &jetbrains_mono_14, kColorAmber, "WOKE ME");

  DrawFilledRect(kAreaOutNone, clipArea, kColorPanel, 9, 1, kColorBorder);
  DrawTextCenter(kAreaOutNone, clipArea, &jetbrains_mono_14, kColorMuted, "NONE");
}

void Lucid::DrawConditions(const lv_area_t* clipArea) {
  DrawTextCenter({8, 6, 232, 28}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "CONDITIONS");
  DrawTextCenter({8, 29, 232, 45}, clipArea, &jetbrains_mono_14, kColorMuted, "Pick all that apply");

  for (uint8_t i = 0; i < 8; ++i) {
    const lv_area_t a = ConditionArea(i);
    const bool on = (selectedConditions & (1U << i)) != 0U;
    const lv_color_t accent = (i == 0) ? kColorGreen : ((i == 5) ? kColorCyan : ((i == 6) ? kColorIndigo : kColorAmber));
    const lv_color_t bg = (i == 0) ? kColorGreenBg : ((i == 6) ? kColorIndigoBg : ((i == 5) ? LV_COLOR_MAKE(0x12, 0x2A, 0x38) : kColorAmberBg));
    DrawFilledRect(a, clipArea, on ? bg : kColorPanel, 8, on ? 2 : 1, on ? accent : kColorBorder);
    DrawTextCenter(a, clipArea, &jetbrains_mono_14, on ? accent : kColorWhite, kConditionNames[i]);
  }

  DrawFilledRect(kAreaCondDone, clipArea, kColorGreenBg, 10, 2, kColorGreen);
  DrawTextCenter(kAreaCondDone, clipArea, &jetbrains_mono_bold_20, kColorGreen, "DONE");
}

void Lucid::DrawLog(const lv_area_t* clipArea) {
  DrawTextCenter({10, 6, 230, 30}, clipArea, &jetbrains_mono_bold_20, kColorIndigo, "LOGS");

  // Table header: DATE | LEN | CUE | STAT | AVG | DV%
  DrawFilledRect({4, 34, 236, 56}, clipArea, kColorPanel, 6, 1, kColorBorder);
  for (const auto& c : kLogCols) {
    DrawTextCenter({c.x1, 34, c.x2, 56}, clipArea, &jetbrains_mono_14, kColorCyan, c.label);
  }

  if (recentCount == 0) {
    DrawTextCenter({12, 100, 228, 140}, clipArea, &jetbrains_mono_14, kColorDim, "No nights logged yet");
  } else {
    for (uint8_t i = 0; i < recentCount; ++i) {
      const auto& r = recentNights[i];
      const lv_coord_t y1 = static_cast<lv_coord_t>(62 + i * 26);
      const lv_coord_t y2 = static_cast<lv_coord_t>(y1 + 22);
      DrawFilledRect({4, y1, 236, y2}, clipArea, (i % 2) == 0 ? kColorPanel : kColorBg, 4);

      const uint8_t out = r.outcome & 3U;
      const lv_color_t statCol = (out == 3) ? kColorGreen : ((out == 2) ? kColorIndigo : ((out == 1) ? kColorWhite : kColorMuted));
      const lv_color_t rowCol = (out == 0) ? kColorMuted : kColorWhite;

      char buf[8];
      std::snprintf(buf, sizeof(buf), "%02u/%02u", r.month, r.day);
      DrawTextCenter({kLogCols[0].x1, y1, kLogCols[0].x2, y2}, clipArea, &jetbrains_mono_14, rowCol, buf);

      std::snprintf(buf, sizeof(buf), "%uh%02u", r.sleepMinutes / 60U, r.sleepMinutes % 60U);
      DrawTextCenter({kLogCols[1].x1, y1, kLogCols[1].x2, y2}, clipArea, &jetbrains_mono_14, rowCol, buf);

      std::snprintf(buf, sizeof(buf), "%u", r.cuesFired);
      DrawTextCenter({kLogCols[2].x1, y1, kLogCols[2].x2, y2}, clipArea, &jetbrains_mono_14, rowCol, buf);

      DrawTextCenter({kLogCols[3].x1, y1, kLogCols[3].x2, y2}, clipArea, &jetbrains_mono_14, statCol, kOutcomeShort[out]);

      if (r.avgHr > 0) {
        std::snprintf(buf, sizeof(buf), "%u", r.avgHr);
        DrawTextCenter({kLogCols[4].x1, y1, kLogCols[4].x2, y2}, clipArea, &jetbrains_mono_14, rowCol, buf);
      } else {
        DrawTextCenter({kLogCols[4].x1, y1, kLogCols[4].x2, y2}, clipArea, &jetbrains_mono_14, kColorMuted, "--");
      }

      const int8_t dv = recentDvPct[i];
      if (dv == -128) {
        DrawTextCenter({kLogCols[5].x1, y1, kLogCols[5].x2, y2}, clipArea, &jetbrains_mono_14, kColorMuted, "--");
      } else {
        std::snprintf(buf, sizeof(buf), dv > 0 ? "+%d" : "%d", static_cast<int>(dv));
        const lv_color_t dvCol = (dv > 0) ? kColorAmber : ((dv < 0) ? kColorGreen : kColorMuted);
        DrawTextCenter({kLogCols[5].x1, y1, kLogCols[5].x2, y2}, clipArea, &jetbrains_mono_14, dvCol, buf);
      }
    }
  }

  DrawFilledRect(kAreaSubBack, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter(kAreaSubBack, clipArea, &jetbrains_mono_14, kColorWhite, "BACK");
}
