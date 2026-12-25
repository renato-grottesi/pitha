#include "displayapp/screens/Breathe.h"
#include "displayapp/screens/BentoUi.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace Pinetime::Applications::Screens;
using Mode = Pinetime::Controllers::BreatheController::Mode;
using Phase = Pinetime::Controllers::BreatheController::Phase;

static_assert(sizeof(Breathe) <= 1024, "Breathe must stay lean on FreeRTOS heap");

namespace {
  // Visual palette: serene OLED black with vibrant emerald breathing circle
  constexpr lv_color_t kColorBg = LV_COLOR_BLACK;
  constexpr lv_color_t kColorCircle = LV_COLOR_MAKE(0x1E, 0xC8, 0x5E);
  constexpr uint8_t kCircleR = 0x1E;
  constexpr uint8_t kCircleG = 0xC8;
  constexpr uint8_t kCircleB = 0x5E;

  constexpr lv_color_t kColorEmeraldText = LV_COLOR_MAKE(0x2E, 0xE0, 0x76);
  constexpr lv_color_t kColorMintText = LV_COLOR_MAKE(0x88, 0xD8, 0xC0);

  lv_color_t ScoreTierColor(uint8_t score) {
    if (score >= 80U) {
      return BentoUi::kGreen;
    }
    if (score >= 60U) {
      return kColorMintText;
    }
    if (score >= 40U) {
      return LV_COLOR_WHITE;
    }
    return BentoUi::kMuted;
  }

  const char* ScoreTierHex(uint8_t score) {
    if (score >= 80U) {
      return "#2EE076";
    }
    if (score >= 60U) {
      return "#88D8C0";
    }
    if (score >= 40U) {
      return "#FFFFFF";
    }
    return "#B0B0B0";
  }

  // Canvas & circle geometry (strictly disjoint from top y=0..31 and bottom y=202..239 HUD bars)
  constexpr lv_coord_t kCanvasTop = 32;
  constexpr lv_coord_t kCanvasHeight = 170;
  constexpr lv_coord_t kCanvasBottom = kCanvasTop + kCanvasHeight - 1; // 201
  constexpr float kCircleCx = 120.0f;
  constexpr float kCircleCy = 117.0f;
  constexpr float kRadiusMin = 24.0f;
  constexpr float kRadiusMax = 76.0f;
  constexpr int32_t kDirtyBands = 8;

  constexpr const char* kModeBtnLabels[4] = {
    "Resonance\n#78E098 5.5-5.5#",
    "Box\n#78E098 4-4-4-4#",
    "Relax\n#78E098 4-7-8#",
    "Extended\n#78E098 4-6#",
  };

  constexpr const char* kDurationBtnLabels[4] = {
    "4 min",
    "8 min",
    "12 min",
    "16 min",
  };

  // Bypass global -fno-builtin so Cortex-M4F emits 14-cycle vsqrt.f32 and 1-cycle vabs.f32
  __attribute__((always_inline)) inline float FastSqrt(float x) {
#if defined(__ARM_FP) && (__ARM_FP & 4)
    float res;
    __asm__("vsqrt.f32 %0, %1" : "=t"(res) : "t"(x));
    return res;
#else
    return std::sqrt(x);
#endif
  }

  __attribute__((always_inline)) inline float FastAbs(float x) {
#if defined(__ARM_FP) && (__ARM_FP & 4)
    float res;
    __asm__("vabs.f32 %0, %1" : "=t"(res) : "t"(x));
    return res;
#else
    return std::fabs(x);
#endif
  }

  inline lv_color_t BlendCirclePixel(float cov) {
    const float c = std::clamp(cov, 0.0f, 1.0f);
    const uint8_t r8 = static_cast<uint8_t>(static_cast<float>(kCircleR) * c + 0.5f);
    const uint8_t g8 = static_cast<uint8_t>(static_cast<float>(kCircleG) * c + 0.5f);
    const uint8_t b8 = static_cast<uint8_t>(static_cast<float>(kCircleB) * c + 0.5f);
    return LV_COLOR_MAKE(r8, g8, b8);
  }

  void BtnEventHandler(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<Breathe*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnButtonEvent(obj, event);
    }
  }
}

Breathe::Breathe(Controllers::BreatheController& breatheController, Controllers::MotorController& motorController)
  : breathe {breatheController}, motorController {motorController} {

  selectedMode = breathe.GetMode();
  if (breathe.IsRunning()) {
    BuildView(UiView::Running);
  } else if (breathe.HasSummary()) {
    BuildView(UiView::Summary);
  } else {
    BuildView(UiView::SelectMode);
  }

  // 33 ms (~30 FPS) at HIGH prio so dirty rects are queued right before LVGL's MID-prio refr task
  taskRefresh = lv_task_create(RefreshTaskCallback, 33, LV_TASK_PRIO_HIGH, this);
}

Breathe::~Breathe() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void Breathe::ClearWidgetPointers() {
  lblTitle = nullptr;
  btnGrid.fill(nullptr);
  canvasObj = nullptr;
  lblTimer = nullptr;
  lblHr = nullptr;
  lblSync = nullptr;
  lblPhase = nullptr;
  btnStop = nullptr;
  btnDone = nullptr;
  btnStats = nullptr;
}

void Breathe::BuildView(UiView view) {
  lv_obj_clean(lv_scr_act());
  ClearWidgetPointers();
  currentView = view;
  pendingView = view;
  uiRebuildPending = false;

  switch (view) {
    case UiView::SelectMode:
      BuildModeSelect();
      break;
    case UiView::SelectDuration:
      BuildDurationSelect();
      break;
    case UiView::Running:
      BuildRunning();
      break;
    case UiView::Summary:
      BuildSummary();
      break;
    case UiView::Stats:
      BuildStats();
      break;
  }
}

void Breathe::BuildModeSelect() {
  BentoUi::SetScreenBg();
  lblTitle = BentoUi::MakeLabel(lv_scr_act(), "Breathe", LV_COLOR_WHITE, &jetbrains_mono_bold_20);
  lv_obj_set_pos(lblTitle, 6, 8);

  btnStats = BentoUi::MakeButton(lv_scr_act(), 102, 4, 134, 30, 15, BentoUi::kGreenBg, BentoUi::kGreen, 1, this, BtnEventHandler);

  lv_obj_t* lblPill = BentoUi::MakeLabel(btnStats, "", LV_COLOR_WHITE, nullptr, false);
  lv_label_set_recolor(lblPill, true);
  const auto& st = breathe.GetStats();
  if (st.totalSessions == 0U) {
    lv_label_set_text_static(lblPill, "#34D399 Stats#");
  } else {
    const uint16_t streak = breathe.GetEffectiveStreak();
    if (st.totalMinutes < 1000U) {
      lv_label_set_text_fmt(lblPill, "#34D399 %ud# | %lum", static_cast<unsigned>(streak), static_cast<unsigned long>(st.totalMinutes));
    } else {
      lv_label_set_text_fmt(lblPill,
                            "#34D399 %ud# | %luh",
                            static_cast<unsigned>(streak),
                            static_cast<unsigned long>(st.totalMinutes / 60U));
    }
  }
  lv_obj_align(lblPill, btnStats, LV_ALIGN_CENTER, 0, 0);

  for (size_t i = 0; i < 4; ++i) {
    const lv_coord_t x = (i % 2 == 0) ? 4 : 122;
    const lv_coord_t y = (i < 2) ? 42 : 142;
    lv_obj_t* btn = BentoUi::MakeButton(lv_scr_act(), x, y, 114, 88, 14, BentoUi::kSurface, BentoUi::kBorder, 1, this, BtnEventHandler);

    lv_obj_t* lbl = BentoUi::MakeLabel(btn, kModeBtnLabels[i], LV_COLOR_WHITE);
    lv_label_set_recolor(lbl, true);
    lv_label_set_align(lbl, LV_LABEL_ALIGN_CENTER);
    lv_obj_align(lbl, btn, LV_ALIGN_CENTER, 0, 0);

    btnGrid[i] = btn;
  }
}

void Breathe::BuildDurationSelect() {
  BentoUi::SetScreenBg();
  const auto& spec = Controllers::BreatheController::GetModeSpec(selectedMode);

  lblTitle = BentoUi::MakeLabel(lv_scr_act(), spec.name, BentoUi::kGreen, &jetbrains_mono_bold_20);
  lv_label_set_align(lblTitle, LV_LABEL_ALIGN_CENTER);
  lv_obj_align(lblTitle, lv_scr_act(), LV_ALIGN_IN_TOP_MID, 0, 8);

  for (size_t i = 0; i < 4; ++i) {
    const lv_coord_t x = (i % 2 == 0) ? 4 : 122;
    const lv_coord_t y = (i < 2) ? 42 : 142;
    btnGrid[i] = BentoUi::MakeLabeledButton(
      lv_scr_act(), x, y, 114, 88, 14, BentoUi::kSurface, BentoUi::kGreen, 1, kDurationBtnLabels[i], LV_COLOR_WHITE, &jetbrains_mono_bold_20, this, BtnEventHandler);
  }
}

void Breathe::BuildRunning() {
  lv_obj_set_style_local_bg_color(lv_scr_act(), LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, kColorBg);
  // Dedicated circle canvas strictly disjoint from top & bottom HUD bars
  canvasObj = lv_obj_create(lv_scr_act(), nullptr);
  canvasObj->user_data = this;
  lv_obj_set_pos(canvasObj, 0, kCanvasTop);
  lv_obj_set_size(canvasObj, LV_HOR_RES, kCanvasHeight);
  lv_obj_set_click(canvasObj, false);
  lv_obj_set_style_local_bg_opa(canvasObj, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, LV_OPA_TRANSP);
  lv_obj_set_style_local_border_width(canvasObj, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, 0);
  lv_obj_set_design_cb(canvasObj, CircleDesignCallback);

  // Top bar: remaining MM:SS (left), live HR (center), breath-heart sync % (right)
  lblTimer = BentoUi::MakeLabel(lv_scr_act(), "00:00", LV_COLOR_WHITE, nullptr, false);
  lv_obj_set_pos(lblTimer, 8, 6);

  lblHr = BentoUi::MakeLabel(lv_scr_act(), "#FB7185 " "\xEF\x88\x9E" "# --", LV_COLOR_WHITE, nullptr, false);
  lv_label_set_recolor(lblHr, true);
  lv_obj_align(lblHr, lv_scr_act(), LV_ALIGN_IN_TOP_MID, 0, 6);

  lblSync = BentoUi::MakeLabel(lv_scr_act(), "--%", BentoUi::kMuted, nullptr, false);
  lv_obj_align(lblSync, lv_scr_act(), LV_ALIGN_IN_TOP_RIGHT, -8, 6);
  lv_obj_set_auto_realign(lblSync, true);

  // Bottom bar: phase cue (left) and Stop button (right)
  lblPhase = BentoUi::MakeLabel(lv_scr_act(), "INHALE", BentoUi::kGreen);
  lv_obj_set_pos(lblPhase, 12, 210);

  btnStop = BentoUi::MakeLabeledButton(lv_scr_act(), 154, 204, 78, 32, 10, BentoUi::kCoralBg, BentoUi::kCoral, 1, "Stop", BentoUi::kCoral, &jetbrains_mono_14, this, BtnEventHandler);

  const TickType_t now = xTaskGetTickCount();
  const float frac = breathe.GetCircleFraction(now);
  currentRadius = kRadiusMin + (kRadiusMax - kRadiusMin) * frac;
  lastDrawnRadius = currentRadius;
  hasPrevRadius = true;

  UpdateRunningHud(now, true);
  lv_obj_invalidate(canvasObj);
}

void Breathe::BuildSummary() {
  BentoUi::SetScreenBg();
  const auto& s = breathe.GetSummary();
  const auto& spec = Controllers::BreatheController::GetModeSpec(s.mode);

  const lv_color_t tCol = s.AnyNewBest() ? BentoUi::kAmber : BentoUi::kGreen;
  const char* tText = s.AnyNewBest() ? "NEW BEST!" : (s.isFirstSession ? "First Session!" : "Session Done");
  lblTitle = BentoUi::MakeLabel(lv_scr_act(), tText, tCol, &jetbrains_mono_bold_20);
  lv_label_set_align(lblTitle, LV_LABEL_ALIGN_CENTER);
  lv_obj_align(lblTitle, lv_scr_act(), LV_ALIGN_IN_TOP_MID, 0, 4);

  lv_obj_t* lblSub = BentoUi::MakeLabel(lv_scr_act(), "", BentoUi::kMuted, &jetbrains_mono_14, false);
  lv_label_set_text_fmt(lblSub, "%s - %ud", spec.name, static_cast<unsigned>(s.streakDays));
  lv_obj_align(lblSub, lv_scr_act(), LV_ALIGN_IN_TOP_MID, 0, 28);

  lv_obj_t* card = BentoUi::MakeCard(lv_scr_act(), 8, 52, 224, 130, 14, BentoUi::kBarBg, s.AnyNewBest() ? BentoUi::kAmber : BentoUi::kGreen, 1);

  if (s.hasHrData) {
    lv_obj_t* line1 = BentoUi::MakeLabel(card, "", ScoreTierColor(s.calmScore), nullptr, false);
    lv_label_set_text_fmt(line1,
                          "%u - %s",
                          static_cast<unsigned>(s.calmScore),
                          Controllers::BreatheController::GetScoreTierName(s.calmScore));
    lv_obj_align(line1, card, LV_ALIGN_IN_TOP_MID, 0, 8);

    lv_obj_t* line2 = BentoUi::MakeLabel(card, "", LV_COLOR_WHITE, nullptr, false);
    lv_label_set_text_fmt(line2, "HR %u -> %u bpm", static_cast<unsigned>(s.startHr), static_cast<unsigned>(s.endHr));
    lv_obj_align(line2, card, LV_ALIGN_IN_TOP_MID, 0, 38);

    const int minDelta = static_cast<int>(s.minHr) - static_cast<int>(s.startHr);
    lv_obj_t* line3 = BentoUi::MakeLabel(card, "", (minDelta <= 0) ? BentoUi::kGreen : BentoUi::kMuted, nullptr, false);
    lv_label_set_text_fmt(line3, "Min %u (%+d)", static_cast<unsigned>(s.minHr), minDelta);
    lv_obj_align(line3, card, LV_ALIGN_IN_TOP_MID, 0, 68);

    lv_obj_t* line4 = BentoUi::MakeLabel(card, "", (s.hasSyncData && s.avgSyncPct >= 50U) ? BentoUi::kGreen : BentoUi::kMuted, nullptr, false);
    if (s.hasSyncData) {
      lv_label_set_text_fmt(line4, "Sync %u%%  %uc", static_cast<unsigned>(s.avgSyncPct), static_cast<unsigned>(s.completedCycles));
    } else {
      lv_label_set_text_fmt(line4, "Sync --  %uc", static_cast<unsigned>(s.completedCycles));
    }
    lv_obj_align(line4, card, LV_ALIGN_IN_TOP_MID, 0, 98);
  } else {
    const unsigned mins = s.elapsedSeconds / 60U;
    const unsigned secs = s.elapsedSeconds % 60U;

    lv_obj_t* line1 = BentoUi::MakeLabel(card, "", LV_COLOR_WHITE, nullptr, false);
    lv_label_set_text_fmt(line1, "Time %um %02us", mins, secs);
    lv_obj_align(line1, card, LV_ALIGN_IN_TOP_MID, 0, 16);

    lv_obj_t* line2 = BentoUi::MakeLabel(card, "", BentoUi::kGreen, nullptr, false);
    lv_label_set_text_fmt(line2, "Cycles %u", static_cast<unsigned>(s.completedCycles));
    lv_obj_align(line2, card, LV_ALIGN_IN_TOP_MID, 0, 50);

    lv_obj_t* line3 = BentoUi::MakeLabel(card, "HR: no lock", BentoUi::kMuted);
    lv_obj_align(line3, card, LV_ALIGN_IN_TOP_MID, 0, 84);
  }

  btnDone = BentoUi::MakeLabeledButton(lv_scr_act(), 38, 190, 164, 44, 12, BentoUi::kGreenBg, BentoUi::kGreen, 1, "Done", BentoUi::kGreen, &jetbrains_mono_bold_20, this, BtnEventHandler);
}

void Breathe::BuildStats() {
  BentoUi::SetScreenBg();
  const auto& st = breathe.GetStats();
  const uint16_t curStreak = breathe.GetEffectiveStreak();

  lblTitle = BentoUi::MakeLabel(lv_scr_act(), "Mindful Stats", BentoUi::kGreen, &jetbrains_mono_bold_20);
  lv_label_set_align(lblTitle, LV_LABEL_ALIGN_CENTER);
  lv_obj_align(lblTitle, lv_scr_act(), LV_ALIGN_IN_TOP_MID, 0, 4);

  lv_obj_t* card = BentoUi::MakeCard(lv_scr_act(), 6, 30, 228, 82, 12, BentoUi::kBarBg, BentoUi::kBorder, 1);

  lv_obj_t* row1 = BentoUi::MakeLabel(card, "", LV_COLOR_WHITE, nullptr, false);
  lv_label_set_recolor(row1, true);
  lv_label_set_text_fmt(row1,
                        "#34D399 %ud# streak  #34D399 %lum#",
                        static_cast<unsigned>(curStreak),
                        static_cast<unsigned long>(st.totalMinutes));
  lv_obj_align(row1, card, LV_ALIGN_IN_TOP_MID, 0, 6);

  lv_obj_t* row2 = BentoUi::MakeLabel(card, "", BentoUi::kMuted, nullptr, false);
  lv_label_set_recolor(row2, true);
  lv_label_set_text_fmt(row2,
                        "%s  Best #F5A623 %ud#",
                        Controllers::BreatheController::GetRankName(st.totalMinutes),
                        static_cast<unsigned>(st.bestStreak));
  lv_obj_align(row2, card, LV_ALIGN_IN_TOP_MID, 0, 30);

  lv_obj_t* row3 = BentoUi::MakeLabel(card, "", BentoUi::kMuted, nullptr, false);
  lv_label_set_recolor(row3, true);
  if (st.bestScore > 0U || st.lowestHr > 0U) {
    lv_label_set_text_fmt(row3,
                          "PR #34D399 %u# | %u%% | %u",
                          static_cast<unsigned>(st.bestScore),
                          static_cast<unsigned>(st.bestSyncPct),
                          static_cast<unsigned>(st.lowestHr));
  } else {
    lv_label_set_text_static(row3, "PR --");
  }
  lv_obj_align(row3, card, LV_ALIGN_IN_TOP_MID, 0, 54);

  lv_obj_t* lblRecent = BentoUi::MakeLabel(lv_scr_act(), "Recent", BentoUi::kMuted, &jetbrains_mono_14);
  lv_obj_set_pos(lblRecent, 10, 118);

  lv_obj_t* lblCount = BentoUi::MakeLabel(lv_scr_act(), "", BentoUi::kDotOff, &jetbrains_mono_14, false);
  lv_label_set_text_fmt(lblCount, "%u total", static_cast<unsigned>(st.totalSessions));
  lv_obj_align(lblCount, lv_scr_act(), LV_ALIGN_IN_TOP_RIGHT, -10, 118);

  Controllers::BreatheController::SessionRecord recent[4];
  const size_t nRecent = breathe.LoadRecentSessions(recent, 4U);
  if (nRecent == 0U) {
    lv_obj_t* lblEmpty = lv_label_create(lv_scr_act(), nullptr);
    lv_label_set_align(lblEmpty, LV_LABEL_ALIGN_CENTER);
    lv_obj_set_style_local_text_color(lblEmpty, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kDotOff);
    lv_label_set_text_static(lblEmpty, "No sessions yet\nStart breathing!");
    lv_obj_align(lblEmpty, lv_scr_act(), LV_ALIGN_IN_TOP_MID, 0, 162);
    return;
  }

  for (size_t i = 0; i < nRecent; ++i) {
    const auto& rec = recent[i];
    const auto& spec = Controllers::BreatheController::GetModeSpec(static_cast<Mode>(rec.mode));
    const unsigned mins = std::max<unsigned>(1U, (static_cast<unsigned>(rec.elapsedSeconds) + 30U) / 60U);

    lv_obj_t* lblRow = lv_label_create(lv_scr_act(), nullptr);
    lv_label_set_recolor(lblRow, true);
    lv_obj_set_style_local_text_color(lblRow, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);

    const bool hasDate = (rec.month >= 1U && rec.month <= 12U && rec.day >= 1U && rec.day <= 31U);
    const bool hasHr = (rec.flags & Controllers::BreatheController::kFlagHasHrData) != 0U;

    if (hasDate && hasHr) {
      lv_label_set_text_fmt(lblRow,
                            "#909090 %02u/%02u# %-3s %2um %s %3u#",
                            static_cast<unsigned>(rec.month),
                            static_cast<unsigned>(rec.day),
                            spec.shortName,
                            mins,
                            ScoreTierHex(rec.calmScore),
                            static_cast<unsigned>(rec.calmScore));
    } else if (hasDate) {
      lv_label_set_text_fmt(lblRow,
                            "#909090 %02u/%02u# %-3s %2um #909090  --#",
                            static_cast<unsigned>(rec.month),
                            static_cast<unsigned>(rec.day),
                            spec.shortName,
                            mins);
    } else if (hasHr) {
      lv_label_set_text_fmt(lblRow,
                            "#909090 --/--# %-3s %2um %s %3u#",
                            spec.shortName,
                            mins,
                            ScoreTierHex(rec.calmScore),
                            static_cast<unsigned>(rec.calmScore));
    } else {
      lv_label_set_text_fmt(lblRow, "#909090 --/--# %-3s %2um #909090  --#", spec.shortName, mins);
    }
    lv_obj_set_pos(lblRow, 8, static_cast<lv_coord_t>(142 + i * 24));
  }
}

void Breathe::UpdateRunningHud(TickType_t nowTick, bool force) {
  displayedSeconds = breathe.GetRemainingSeconds(nowTick);
  if (force || displayedSeconds.IsUpdated()) {
    const uint32_t total = displayedSeconds.Get();
    lv_label_set_text_fmt(lblTimer, "%02lu:%02lu", static_cast<unsigned long>(total / 60U), static_cast<unsigned long>(total % 60U));
  }

  displayedHr = breathe.GetLiveHr();
  if (force || displayedHr.IsUpdated()) {
    const uint8_t hr = displayedHr.Get();
    if (hr > 0U) {
      lv_label_set_text_fmt(lblHr, "#FF4558 %s# %u", Symbols::heartBeat, static_cast<unsigned>(hr));
    } else {
      lv_label_set_text_fmt(lblHr, "#FF4558 %s# --", Symbols::heartBeat);
    }
    lv_obj_align(lblHr, lv_scr_act(), LV_ALIGN_IN_TOP_MID, 0, 6);
  }

  displayedSync = breathe.GetLiveSyncPct();
  if (force || displayedSync.IsUpdated()) {
    const int8_t sync = displayedSync.Get();
    if (sync >= 0) {
      lv_obj_set_style_local_text_color(lblSync,
                                        LV_LABEL_PART_MAIN,
                                        LV_STATE_DEFAULT,
                                        (sync >= 50) ? kColorEmeraldText : LV_COLOR_WHITE);
      lv_label_set_text_fmt(lblSync, "%d%%", static_cast<int>(sync));
    } else {
      lv_obj_set_style_local_text_color(lblSync, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kMuted);
      lv_label_set_text_static(lblSync, "--%");
    }
  }

  displayedPhase = breathe.GetPhase();
  if (force || displayedPhase.IsUpdated()) {
    switch (displayedPhase.Get()) {
      case Phase::Inhale:
        lv_obj_set_style_local_text_color(lblPhase, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, kColorEmeraldText);
        lv_label_set_text_static(lblPhase, "INHALE");
        break;
      case Phase::HoldIn:
      case Phase::HoldOut:
        lv_obj_set_style_local_text_color(lblPhase, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, kColorMintText);
        lv_label_set_text_static(lblPhase, "HOLD");
        break;
      case Phase::Exhale:
        lv_obj_set_style_local_text_color(lblPhase, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kMuted);
        lv_label_set_text_static(lblPhase, "EXHALE");
        break;
      case Phase::Idle:
      case Phase::Completed:
        break;
    }
  }
}

void Breathe::InvalidateCircleDelta(float prevR, float currR) {
  if (canvasObj == nullptr) {
    return;
  }

  if (!hasPrevRadius) {
    lv_obj_invalidate(canvasObj);
    hasPrevRadius = true;
    return;
  }

  if (FastAbs(currR - prevR) < 0.20f) {
    return;
  }

  // Only invalidate the thin moving ring between rInner and rOuter using 8 horizontal bands
  // (at most 14 dirty rects, skipping ~85-92% of the unchanged solid green interior & black exterior).
  const float rOuter = std::max(prevR, currR) + 1.5f;
  const float rInner = std::max(0.0f, std::min(prevR, currR) - 1.5f);
  const float rOuter2 = rOuter * rOuter;
  const float rInner2 = rInner * rInner;

  const int32_t yTop = std::max<int32_t>(kCanvasTop, static_cast<int32_t>(std::floor(kCircleCy - rOuter)));
  const int32_t yBot = std::min<int32_t>(kCanvasBottom, static_cast<int32_t>(std::ceil(kCircleCy + rOuter)));
  const int32_t totalH = yBot - yTop + 1;
  if (totalH <= 0) {
    return;
  }

  for (int32_t b = 0; b < kDirtyBands; ++b) {
    const int32_t by1 = yTop + (b * totalH) / kDirtyBands;
    const int32_t by2 = yTop + ((b + 1) * totalH) / kDirtyBands - 1;
    if (by1 > by2) {
      continue;
    }

    const float dyTop = static_cast<float>(by1) - kCircleCy;
    const float dyBot = static_cast<float>(by2) - kCircleCy;
    const float absTop = FastAbs(dyTop);
    const float absBot = FastAbs(dyBot);
    const float minDy = (dyTop <= 0.0f && dyBot >= 0.0f) ? 0.0f : std::min(absTop, absBot);
    const float maxDy = std::max(absTop, absBot);

    if (minDy >= rOuter) {
      continue;
    }
    const float outerSpan = FastSqrt(rOuter2 - minDy * minDy);
    const int32_t xOutL = std::clamp<int32_t>(static_cast<int32_t>(std::floor(kCircleCx - outerSpan)), 0, LV_HOR_RES - 1);
    const int32_t xOutR = std::clamp<int32_t>(static_cast<int32_t>(std::ceil(kCircleCx + outerSpan)), 0, LV_HOR_RES - 1);

    if (maxDy < rInner) {
      const float innerSpan = FastSqrt(rInner2 - maxDy * maxDy);
      const int32_t xInL = std::clamp<int32_t>(static_cast<int32_t>(std::ceil(kCircleCx - innerSpan)), xOutL, xOutR);
      const int32_t xInR = std::clamp<int32_t>(static_cast<int32_t>(std::floor(kCircleCx + innerSpan)), xOutL, xOutR);

      if (xInL + 2 < xInR) {
        const lv_area_t leftArc {static_cast<lv_coord_t>(xOutL),
                                 static_cast<lv_coord_t>(by1),
                                 static_cast<lv_coord_t>(xInL),
                                 static_cast<lv_coord_t>(by2)};
        const lv_area_t rightArc {static_cast<lv_coord_t>(xInR),
                                  static_cast<lv_coord_t>(by1),
                                  static_cast<lv_coord_t>(xOutR),
                                  static_cast<lv_coord_t>(by2)};
        lv_obj_invalidate_area(canvasObj, &leftArc);
        lv_obj_invalidate_area(canvasObj, &rightArc);
        continue;
      }
    }

    const lv_area_t fullBand {static_cast<lv_coord_t>(xOutL),
                              static_cast<lv_coord_t>(by1),
                              static_cast<lv_coord_t>(xOutR),
                              static_cast<lv_coord_t>(by2)};
    lv_obj_invalidate_area(canvasObj, &fullBand);
  }
}

lv_design_res_t Breathe::CircleDesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
  if (mode == LV_DESIGN_COVER_CHK) {
    return LV_DESIGN_RES_COVER;
  }
  if (mode == LV_DESIGN_DRAW_MAIN) {
    auto* screen = static_cast<Breathe*>(obj->user_data);
    if (screen != nullptr) {
      screen->DrawCircle(obj, clipArea);
    }
  }
  return LV_DESIGN_RES_OK;
}

void Breathe::DrawCircle(lv_obj_t* obj, const lv_area_t* clipArea) {
  lv_disp_t* disp = _lv_refr_get_disp_refreshing();
  lv_disp_buf_t* vdb = lv_disp_get_buf(disp);
  const lv_area_t* dispArea = &vdb->area;
  auto* dispBuf = static_cast<lv_color_t*>(vdb->buf_act);

  lv_area_t objClip;
  if (!_lv_area_intersect(&objClip, clipArea, &obj->coords)) {
    return;
  }
  lv_area_t drawArea;
  if (!_lv_area_intersect(&drawArea, &objClip, dispArea)) {
    return;
  }

  const int32_t dispW = lv_area_get_width(dispArea);
  const int32_t xStart = drawArea.x1;
  const int32_t xEnd = drawArea.x2;

  const float r = currentRadius;
  const float rOut = r + 0.5f;
  const float rIn = std::max(0.0f, r - 0.5f);
  const float rOut2 = rOut * rOut;
  const float rIn2 = rIn * rIn;

  for (int32_t y = drawArea.y1; y <= drawArea.y2; ++y) {
    lv_color_t* row = dispBuf + (y - dispArea->y1) * dispW + (xStart - dispArea->x1);
    const float dy = static_cast<float>(y) - kCircleCy;
    const float dy2 = dy * dy;

    if (dy2 >= rOut2) {
      for (int32_t x = xStart; x <= xEnd; ++x) {
        *row++ = kColorBg;
      }
      continue;
    }

    const float xOutSpan = FastSqrt(rOut2 - dy2);
    const int32_t outerL = static_cast<int32_t>(std::floor(kCircleCx - xOutSpan));
    const int32_t outerR = static_cast<int32_t>(std::ceil(kCircleCx + xOutSpan));

    int32_t innerL = outerR + 1;
    int32_t innerR = outerL - 1;
    if (dy2 < rIn2) {
      const float xInSpan = FastSqrt(rIn2 - dy2);
      innerL = static_cast<int32_t>(std::ceil(kCircleCx - xInSpan));
      innerR = static_cast<int32_t>(std::floor(kCircleCx + xInSpan));
    }

    int32_t x = xStart;

    // 1. Left exterior background
    const int32_t bgLeftEnd = std::min(xEnd, outerL - 1);
    while (x <= bgLeftEnd) {
      *row++ = kColorBg;
      ++x;
    }

    // 2. Left AA edge (or full cap when no solid interior on this row)
    const int32_t aaLeftEnd = (innerL <= innerR) ? std::min(xEnd, innerL - 1) : std::min(xEnd, outerR);
    while (x <= aaLeftEnd) {
      const float dx = static_cast<float>(x) - kCircleCx;
      const float dist = FastSqrt(dx * dx + dy2);
      *row++ = BlendCirclePixel(rOut - dist);
      ++x;
    }

    // 3. Solid green interior
    if (innerL <= innerR) {
      const int32_t solidEnd = std::min(xEnd, innerR);
      while (x <= solidEnd) {
        *row++ = kColorCircle;
        ++x;
      }

      // 4. Right AA edge
      const int32_t aaRightEnd = std::min(xEnd, outerR);
      while (x <= aaRightEnd) {
        const float dx = static_cast<float>(x) - kCircleCx;
        const float dist = FastSqrt(dx * dx + dy2);
        *row++ = BlendCirclePixel(rOut - dist);
        ++x;
      }
    }

    // 5. Right exterior background
    while (x <= xEnd) {
      *row++ = kColorBg;
      ++x;
    }
  }
}

void Breathe::Refresh() {
  if (isSleeping) {
    return;
  }

  // Handle deferred UI transitions safely outside LVGL input event callbacks
  if (uiRebuildPending) {
    BuildView(pendingView);
    return;
  }

  // Reconcile view with background controller state (e.g. session finished while awake or asleep)
  if (currentView == UiView::Running) {
    if (!breathe.IsRunning()) {
      BuildView(breathe.HasSummary() ? UiView::Summary : UiView::SelectMode);
      return;
    }

    const TickType_t now = xTaskGetTickCount();
    const float frac = breathe.GetCircleFraction(now);
    const float nextRadius = kRadiusMin + (kRadiusMax - kRadiusMin) * frac;

    if (!hasPrevRadius || FastAbs(nextRadius - lastDrawnRadius) >= 0.25f) {
      const float oldR = lastDrawnRadius;
      currentRadius = nextRadius;
      lastDrawnRadius = nextRadius;
      InvalidateCircleDelta(oldR, currentRadius);
    }
    UpdateRunningHud(now, false);
  } else if (currentView != UiView::Summary && breathe.HasSummary() && !breathe.IsRunning()) {
    BuildView(UiView::Summary);
  }
}

void Breathe::OnButtonEvent(lv_obj_t* obj, lv_event_t event) {
  if (event != LV_EVENT_CLICKED) {
    return;
  }

  if (currentView == UiView::SelectMode) {
    if (obj == btnStats) {
      pendingView = UiView::Stats;
      uiRebuildPending = true;
      return;
    }
    for (size_t i = 0; i < 4; ++i) {
      if (obj == btnGrid[i]) {
        selectedMode = static_cast<Mode>(i);
        pendingView = UiView::SelectDuration;
        uiRebuildPending = true;
        return;
      }
    }
  } else if (currentView == UiView::SelectDuration) {
    for (size_t i = 0; i < 4; ++i) {
      if (obj == btnGrid[i]) {
        breathe.Start(selectedMode, Controllers::BreatheController::DurationMinutes[i], motorController);
        pendingView = UiView::Running;
        uiRebuildPending = true;
        return;
      }
    }
  } else if (currentView == UiView::Running && obj == btnStop) {
    breathe.Stop(true);
    pendingView = breathe.HasSummary() ? UiView::Summary : UiView::SelectMode;
    uiRebuildPending = true;
  } else if (currentView == UiView::Summary && obj == btnDone) {
    breathe.ClearSummary();
    pendingView = UiView::SelectMode;
    uiRebuildPending = true;
  }
}

bool Breathe::OnTouchEvent(TouchEvents event) {
  if (event == TouchEvents::SwipeDown && (currentView == UiView::SelectDuration || currentView == UiView::Stats)) {
    pendingView = UiView::SelectMode;
    uiRebuildPending = true;
    return true;
  }
  return false;
}

bool Breathe::OnButtonPushed() {
  if (currentView == UiView::SelectDuration || currentView == UiView::Stats) {
    pendingView = UiView::SelectMode;
    uiRebuildPending = true;
    return true;
  }
  return false;
}

void Breathe::OnDisplaySleep() {
  isSleeping = true;
}

void Breathe::OnDisplayWake() {
  isSleeping = false;
  if (currentView == UiView::Running) {
    if (!breathe.IsRunning()) {
      pendingView = breathe.HasSummary() ? UiView::Summary : UiView::SelectMode;
      uiRebuildPending = true;
    } else {
      const TickType_t now = xTaskGetTickCount();
      const float frac = breathe.GetCircleFraction(now);
      currentRadius = kRadiusMin + (kRadiusMax - kRadiusMin) * frac;
      lastDrawnRadius = currentRadius;
      hasPrevRadius = true;
      if (canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
      UpdateRunningHud(now, true);
    }
  }
}
