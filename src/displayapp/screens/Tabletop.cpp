#include "displayapp/screens/Tabletop.h"
#include "components/fs/FS.h"
#include "components/motion/MotionController.h"
#include "components/motor/MotorController.h"
#include "components/settings/Settings.h"
#include "displayapp/screens/GameMenu.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>

using namespace Pinetime::Applications::Screens;

static_assert(sizeof(Tabletop::ScoreSave) == 24, "Tabletop ScoreSave must stay 24 bytes");
static_assert(sizeof(Tabletop) <= 256, "Tabletop screen must stay lean on FreeRTOS heap");

namespace {
  using GameMenu::DrawFilledRect;
  using GameMenu::DrawTextCenter;
  using GameMenu::kColorAmber;
  using GameMenu::kColorBg;
  using GameMenu::kColorBorder;
  using GameMenu::kColorCyan;
  using GameMenu::kColorGreen;
  using GameMenu::kColorGreenBg;
  using GameMenu::kColorMuted;
  using GameMenu::kColorPanel;
  using GameMenu::kColorWhite;
  using GameMenu::PointInArea;

  constexpr const char* kScoresPath = "/scores.dat";
  constexpr uint32_t kScoresMagic = 0x53435231u; // "SCR1"
  constexpr uint16_t kScoresVersion = 1;
  constexpr uint8_t kRollHysteresisTicks = 10;

  constexpr lv_color_t kColorCyanBg = LV_COLOR_MAKE(0x08, 0x22, 0x2A);
  constexpr lv_color_t kColorIndigo = LV_COLOR_MAKE(0x7B, 0x8F, 0xFF);
  constexpr lv_color_t kColorIndigoBg = LV_COLOR_MAKE(0x18, 0x1D, 0x38);
  constexpr lv_color_t kColorAmberBg = LV_COLOR_MAKE(0x33, 0x25, 0x06);
  constexpr lv_color_t kColorRed = LV_COLOR_MAKE(0xE7, 0x4C, 0x3C);

  constexpr lv_color_t kPlayerColors[4] = {kColorCyan, kColorGreen, kColorAmber, kColorIndigo};

  // Main menu hitboxes
  constexpr lv_area_t kAreaMainDice = {14, 56, 226, 134};
  constexpr lv_area_t kAreaMainScore = {14, 148, 226, 226};

  // Dice hitboxes
  constexpr lv_area_t kAreaCntMinus = {10, 114, 54, 168};
  constexpr lv_area_t kAreaCntPlus = {71, 114, 115, 168};
  constexpr lv_area_t kAreaSideMinus = {125, 114, 169, 168};
  constexpr lv_area_t kAreaSidePlus = {186, 114, 230, 168};
  constexpr lv_area_t kAreaRollBtn = {10, 180, 230, 230};

  // Score menu hitboxes
  constexpr lv_area_t kAreaMenuPrimary = {14, 56, 226, 128};
  constexpr lv_area_t kAreaMenuNew = {14, 142, 226, 200};
  constexpr lv_area_t kAreaMenuBack = {14, 208, 226, 234};

  // Score setup hitboxes
  constexpr lv_area_t kAreaSetupStart = {12, 178, 228, 228};

  // 4x2 delta button layouts
  constexpr int16_t kDownDeltas[8] = {-25, -20, -19, -17, -10, -5, 5, 1};
  constexpr const char* kDownLabels[8] = {"-25", "-20", "-19", "-17", "-10", "-5", "+5", "+1"};
  constexpr lv_color_t kDownColors[8] = {kColorRed, kColorRed, kColorAmber, kColorAmber, kColorAmber, kColorMuted, kColorGreen, kColorGreen};

  constexpr int16_t kUpDeltas[8] = {25, 10, 5, 1, -25, -10, -5, -1};
  constexpr const char* kUpLabels[8] = {"+25", "+10", "+5", "+1", "-25", "-10", "-5", "-1"};
  constexpr lv_color_t kUpColors[8] = {kColorCyan, kColorGreen, kColorGreen, kColorGreen, kColorRed, kColorAmber, kColorMuted, kColorMuted};

  constexpr const char* kModeLabels[3] = {"UP 0", "301", "501"};
  constexpr lv_color_t kRollColors[4] = {kColorAmber, kColorCyan, kColorGreen, kColorIndigo};
  constexpr uint8_t kMaxDiceSides = 10;
  constexpr size_t kBold20LineChars = 17; // 212 px / 12 px per glyph

  uint32_t FnvChecksum(const void* data, size_t len) {
    uint32_t h = 2166136261u;
    const auto* b = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
      h ^= b[i];
      h *= 16777619u;
    }
    return h;
  }

  int16_t ModeStartScore(Tabletop::ScoreMode m) {
    if (m == Tabletop::ScoreMode::Down301) {
      return 301;
    }
    if (m == Tabletop::ScoreMode::Down501) {
      return 501;
    }
    return 0;
  }

  lv_area_t PlayerTabArea(uint8_t idx, uint8_t count) {
    const uint8_t n = std::clamp<uint8_t>(count, 1, 4);
    const lv_coord_t totalW = 228;
    const lv_coord_t gap = 4;
    const lv_coord_t tabW = static_cast<lv_coord_t>((totalW - gap * (n - 1)) / n);
    const lv_coord_t x1 = static_cast<lv_coord_t>(6 + idx * (tabW + gap));
    return {x1, 6, static_cast<lv_coord_t>(x1 + tabW - 1), 42};
  }

  lv_area_t DeltaBtnArea(uint8_t idx) {
    const lv_coord_t col = static_cast<lv_coord_t>(idx % 4);
    const lv_coord_t row = static_cast<lv_coord_t>(idx / 4);
    const lv_coord_t x1 = static_cast<lv_coord_t>(8 + col * 57);
    const lv_coord_t y1 = static_cast<lv_coord_t>(132 + row * 52);
    return {x1, y1, static_cast<lv_coord_t>(x1 + 52), static_cast<lv_coord_t>(y1 + 44)};
  }

  lv_design_res_t DesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* screen = static_cast<Tabletop*>(obj->user_data);
    if (screen != nullptr) {
      return screen->OnDesign(clipArea, mode);
    }
    return LV_DESIGN_RES_OK;
  }

  void EventCallback(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<Tabletop*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }
}

Tabletop::Tabletop(Controllers::MotionController& motionController,
                   Controllers::MotorController& motorController,
                   Controllers::Settings& settingsController,
                   Controllers::FS& filesystem)
  : motion {motionController}, motor {motorController}, settings {settingsController}, fs {filesystem} {
  rngState ^= static_cast<uint32_t>(xTaskGetTickCount()) * 2654435761u;
  rngState ^= static_cast<uint32_t>(static_cast<uint16_t>(motion.X())) << 8;
  rngState ^= static_cast<uint32_t>(static_cast<uint16_t>(motion.Y())) << 16;
  if (rngState == 0) {
    rngState = 0x5A17C3E9u;
  }

  LoadScoreSave();

  canvasObj = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_pos(canvasObj, 0, 0);
  lv_obj_set_size(canvasObj, 240, 240);
  lv_obj_set_click(canvasObj, true);
  canvasObj->user_data = this;
  lv_obj_set_design_cb(canvasObj, DesignCallback);
  lv_obj_set_event_cb(canvasObj, EventCallback);
  lv_obj_invalidate(canvasObj);

  taskRefresh = lv_task_create(RefreshTaskCallback, LV_DISP_DEF_REFR_PERIOD, LV_TASK_PRIO_MID, this);
}

Tabletop::~Tabletop() {
  SetShakeEnabled(false);
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void Tabletop::SetShakeEnabled(bool enable) {
  if (enable) {
    if (!tempShakeEnabled && !settings.isWakeUpModeOn(Controllers::Settings::WakeUpMode::Shake)) {
      settings.setWakeUpMode(Controllers::Settings::WakeUpMode::Shake, true);
      tempShakeEnabled = true;
    }
  } else if (tempShakeEnabled) {
    settings.setWakeUpMode(Controllers::Settings::WakeUpMode::Shake, false);
    tempShakeEnabled = false;
  }
}

void Tabletop::SetView(View v) {
  currentView = v;
  if (v == View::Dice) {
    // Always open as a single D6
    diceCount = 1;
    diceSides = 6;
    rollHysteresis = kRollHysteresisTicks;
    RollDice(false);
    SetShakeEnabled(true);
  } else {
    SetShakeEnabled(false);
  }
  if (canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

uint32_t Tabletop::NextRand() {
  uint32_t x = rngState;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rngState = x;
  return x;
}

void Tabletop::RollDice(bool playHaptic) {
  uint16_t total = 0;
  if (diceCount == 1) {
    total = static_cast<uint16_t>(1U + (NextRand() % diceSides));
    if (diceSides == 2) {
      std::snprintf(breakdown, sizeof(breakdown), "%s", (total == 1) ? "HEADS" : "TAILS");
    } else {
      std::snprintf(breakdown, sizeof(breakdown), "%u", total);
    }
  } else {
    size_t pos = 0;
    for (uint8_t i = 0; i < diceCount; ++i) {
      const uint16_t v = static_cast<uint16_t>(1U + (NextRand() % diceSides));
      total = static_cast<uint16_t>(total + v);
      if (pos + 4 < sizeof(breakdown)) {
        pos += static_cast<size_t>(std::snprintf(breakdown + pos, sizeof(breakdown) - pos, (i == 0) ? "%u" : "+%u", v));
      }
    }
    if (pos + 5 < sizeof(breakdown)) {
      std::snprintf(breakdown + pos, sizeof(breakdown) - pos, "=%u", total);
    }
  }
  lastTotal = total;
  rollColorIdx = static_cast<uint8_t>((rollColorIdx + 1U) % 4U);
  if (playHaptic) {
    motor.RunForDuration(28);
    rollHysteresis = kRollHysteresisTicks;
  }
  if (canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

void Tabletop::LoadScoreSave() {
  lfs_file_t f;
  if (fs.FileOpen(&f, kScoresPath, LFS_O_RDONLY) != LFS_ERR_OK) {
    hasSavedScore = false;
    return;
  }
  ScoreSave tmp {};
  const int n = fs.FileRead(&f, reinterpret_cast<uint8_t*>(&tmp), sizeof(tmp));
  fs.FileClose(&f);
  if (n != static_cast<int>(sizeof(tmp)) || tmp.magic != kScoresMagic || tmp.version != kScoresVersion) {
    hasSavedScore = false;
    return;
  }
  if (tmp.checksum != FnvChecksum(&tmp, offsetof(ScoreSave, checksum))) {
    hasSavedScore = false;
    return;
  }
  tmp.numPlayers = std::clamp<uint8_t>(tmp.numPlayers, 1, 4);
  if (tmp.mode > 2) {
    tmp.mode = 0;
  }
  tmp.activePlayer = static_cast<uint8_t>(tmp.activePlayer % tmp.numPlayers);
  save = tmp;
  hasSavedScore = true;
  setupPlayers = save.numPlayers;
  setupMode = static_cast<ScoreMode>(save.mode);
}

void Tabletop::SaveScoreState() {
  save.magic = kScoresMagic;
  save.version = kScoresVersion;
  save.checksum = FnvChecksum(&save, offsetof(ScoreSave, checksum));
  lfs_file_t f;
  if (fs.FileOpen(&f, kScoresPath, LFS_O_RDWR | LFS_O_CREAT | LFS_O_TRUNC) != LFS_ERR_OK) {
    return;
  }
  fs.FileWrite(&f, reinterpret_cast<const uint8_t*>(&save), sizeof(save));
  fs.FileClose(&f);
  hasSavedScore = true;
}

void Tabletop::StartNewScoreGame() {
  save.numPlayers = setupPlayers;
  save.mode = static_cast<uint8_t>(setupMode);
  save.activePlayer = 0;
  const int16_t startVal = ModeStartScore(setupMode);
  for (int i = 0; i < 4; ++i) {
    save.scores[i] = startVal;
  }
  SaveScoreState();
  SetView(View::ScoreActive);
}

void Tabletop::Refresh() {
  if (currentView != View::Dice) {
    return;
  }
  if (motion.CurrentShakeSpeed() >= settings.GetShakeThreshold()) {
    if (rollHysteresis == 0) {
      lv_disp_trig_activity(nullptr);
      RollDice(true);
    }
  } else if (rollHysteresis > 0) {
    --rollHysteresis;
  }
}

bool Tabletop::OnButtonPushed() {
  switch (currentView) {
    case View::Dice:
    case View::ScoreMenu:
      SetView(View::Main);
      return true;
    case View::ScoreSetup:
    case View::ScoreActive:
      SetView(View::ScoreMenu);
      return true;
    case View::Main:
      return false;
  }
  return false;
}

void Tabletop::OnEvent(lv_obj_t*, lv_event_t event) {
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

void Tabletop::HandleTap(lv_coord_t x, lv_coord_t y) {
  switch (currentView) {
    case View::Main:
      if (PointInArea(kAreaMainDice, x, y)) {
        motor.RunUiHaptic(10);
        SetView(View::Dice);
      } else if (PointInArea(kAreaMainScore, x, y)) {
        motor.RunUiHaptic(10);
        SetView(View::ScoreMenu);
      }
      break;

    case View::Dice:
      if (PointInArea(kAreaCntMinus, x, y)) {
        if (diceCount > 1) {
          diceCount--;
          motor.RunUiHaptic(8);
          RollDice(false);
        }
      } else if (PointInArea(kAreaCntPlus, x, y)) {
        if (diceCount < 9) {
          diceCount++;
          motor.RunUiHaptic(8);
          RollDice(false);
        }
      } else if (PointInArea(kAreaSideMinus, x, y)) {
        if (diceSides > 2) {
          diceSides--;
          motor.RunUiHaptic(8);
          RollDice(false);
        }
      } else if (PointInArea(kAreaSidePlus, x, y)) {
        if (diceSides < kMaxDiceSides) {
          diceSides++;
          motor.RunUiHaptic(8);
          RollDice(false);
        }
      } else if (PointInArea(kAreaRollBtn, x, y)) {
        RollDice(true);
      }
      break;

    case View::ScoreMenu:
      if (hasSavedScore && PointInArea(kAreaMenuPrimary, x, y)) {
        motor.RunUiHaptic(10);
        SetView(View::ScoreActive);
      } else if ((hasSavedScore && PointInArea(kAreaMenuNew, x, y)) || (!hasSavedScore && PointInArea(kAreaMenuPrimary, x, y))) {
        motor.RunUiHaptic(10);
        SetView(View::ScoreSetup);
      } else if (PointInArea(kAreaMenuBack, x, y)) {
        motor.RunUiHaptic(10);
        SetView(View::Main);
      }
      break;

    case View::ScoreSetup:
      for (uint8_t i = 0; i < 4; ++i) {
        const lv_coord_t x1 = static_cast<lv_coord_t>(12 + i * 56);
        if (PointInArea({x1, 58, static_cast<lv_coord_t>(x1 + 48), 92}, x, y)) {
          setupPlayers = static_cast<uint8_t>(i + 1);
          motor.RunUiHaptic(8);
          lv_obj_invalidate(canvasObj);
          return;
        }
      }
      for (uint8_t i = 0; i < 3; ++i) {
        const lv_coord_t x1 = static_cast<lv_coord_t>(12 + i * 74);
        if (PointInArea({x1, 122, static_cast<lv_coord_t>(x1 + 68), 162}, x, y)) {
          setupMode = static_cast<ScoreMode>(i);
          motor.RunUiHaptic(8);
          lv_obj_invalidate(canvasObj);
          return;
        }
      }
      if (PointInArea(kAreaSetupStart, x, y)) {
        motor.RunUiHaptic(14);
        StartNewScoreGame();
      }
      break;

    case View::ScoreActive: {
      for (uint8_t i = 0; i < save.numPlayers; ++i) {
        if (PointInArea(PlayerTabArea(i, save.numPlayers), x, y)) {
          save.activePlayer = i;
          motor.RunUiHaptic(8);
          SaveScoreState();
          lv_obj_invalidate(canvasObj);
          return;
        }
      }
      const int16_t* deltas = (save.mode == 0) ? kUpDeltas : kDownDeltas;
      for (uint8_t i = 0; i < 8; ++i) {
        if (PointInArea(DeltaBtnArea(i), x, y)) {
          const int32_t next = static_cast<int32_t>(save.scores[save.activePlayer]) + deltas[i];
          save.scores[save.activePlayer] = static_cast<int16_t>(std::clamp<int32_t>(next, -9999, 9999));
          motor.RunUiHaptic(10);
          SaveScoreState();
          lv_obj_invalidate(canvasObj);
          return;
        }
      }
      break;
    }
  }
}

lv_design_res_t Tabletop::OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode) {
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
    case View::Dice:
      DrawDice(clipArea);
      break;
    case View::ScoreMenu:
      DrawScoreMenu(clipArea);
      break;
    case View::ScoreSetup:
      DrawScoreSetup(clipArea);
      break;
    case View::ScoreActive:
      DrawScoreActive(clipArea);
      break;
  }
  return LV_DESIGN_RES_OK;
}

void Tabletop::DrawMain(const lv_area_t* clipArea) {
  char hdr[24];
  std::snprintf(hdr, sizeof(hdr), "%s TABLETOP", Symbols::dice);
  DrawTextCenter({10, 10, 230, 40}, clipArea, &jetbrains_mono_bold_20, kColorCyan, hdr);

  DrawFilledRect(kAreaMainDice, clipArea, kColorCyanBg, 12, 2, kColorCyan);
  DrawTextCenter({20, 68, 220, 100}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "DICE ROLLER");
  DrawTextCenter({20, 100, 220, 122}, clipArea, &jetbrains_mono_14, kColorCyan, "1D6 | Tap or shake");

  DrawFilledRect(kAreaMainScore, clipArea, kColorIndigoBg, 12, 2, kColorIndigo);
  DrawTextCenter({20, 160, 220, 192}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "SCOREKEEPER");
  DrawTextCenter({20, 192, 220, 214}, clipArea, &jetbrains_mono_14, kColorIndigo, "1-4P | Up/301/501");
}

void Tabletop::DrawDice(const lv_area_t* clipArea) {
  char buf[12];
  const lv_color_t rollCol = kRollColors[rollColorIdx & 3U];
  DrawFilledRect({10, 8, 230, 104}, clipArea, kColorPanel, 12, 2, rollCol);

  if (diceCount == 1) {
    if (diceSides == 2) {
      DrawTextCenter({14, 14, 226, 98}, clipArea, &jetbrains_mono_bold_20, rollCol, breakdown);
    } else {
      DrawTextCenter({14, 14, 226, 98}, clipArea, &jetbrains_mono_42, rollCol, breakdown);
    }
  } else {
    const size_t len = std::strlen(breakdown);
    if (len <= kBold20LineChars) {
      DrawTextCenter({14, 14, 226, 98}, clipArea, &jetbrains_mono_bold_20, rollCol, breakdown);
    } else {
      // Split after the last '+' that fits within the first line
      size_t split = kBold20LineChars;
      for (size_t i = kBold20LineChars; i > 0; --i) {
        if (breakdown[i - 1] == '+') {
          split = i;
          break;
        }
      }
      char line1[20];
      const size_t l1Len = std::min(split, sizeof(line1) - 1);
      std::memcpy(line1, breakdown, l1Len);
      line1[l1Len] = '\0';
      DrawTextCenter({14, 24, 226, 54}, clipArea, &jetbrains_mono_bold_20, rollCol, line1);
      DrawTextCenter({14, 56, 226, 86}, clipArea, &jetbrains_mono_bold_20, rollCol, breakdown + split);
    }
  }

  // COUNT stepper
  DrawFilledRect({10, 114, 115, 168}, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter({12, 117, 113, 134}, clipArea, &jetbrains_mono_14, kColorMuted, "COUNT");
  DrawTextCenter({14, 136, 44, 164}, clipArea, &jetbrains_mono_bold_20, kColorCyan, "-");
  std::snprintf(buf, sizeof(buf), "%u", diceCount);
  DrawTextCenter({44, 136, 81, 164}, clipArea, &jetbrains_mono_bold_20, kColorWhite, buf);
  DrawTextCenter({81, 136, 111, 164}, clipArea, &jetbrains_mono_bold_20, kColorCyan, "+");

  // SIDES stepper
  DrawFilledRect({125, 114, 230, 168}, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter({127, 117, 228, 134}, clipArea, &jetbrains_mono_14, kColorMuted, "SIDES");
  DrawTextCenter({129, 136, 159, 164}, clipArea, &jetbrains_mono_bold_20, kColorCyan, "-");
  std::snprintf(buf, sizeof(buf), "%u", diceSides);
  DrawTextCenter({159, 136, 196, 164}, clipArea, &jetbrains_mono_bold_20, kColorWhite, buf);
  DrawTextCenter({196, 136, 226, 164}, clipArea, &jetbrains_mono_bold_20, kColorCyan, "+");

  // ROLL button (no shake hint text)
  DrawFilledRect(kAreaRollBtn, clipArea, kColorGreenBg, 12, 2, kColorGreen);
  DrawTextCenter(kAreaRollBtn, clipArea, &jetbrains_mono_bold_20, kColorGreen, "ROLL");
}

void Tabletop::DrawScoreMenu(const lv_area_t* clipArea) {
  DrawTextCenter({10, 10, 230, 38}, clipArea, &jetbrains_mono_bold_20, kColorIndigo, "SCOREKEEPER");

  if (hasSavedScore) {
    DrawFilledRect(kAreaMenuPrimary, clipArea, kColorGreenBg, 12, 2, kColorGreen);
    DrawTextCenter({20, 66, 220, 96}, clipArea, &jetbrains_mono_bold_20, kColorGreen, "CONTINUE");
    char sub[20];
    std::snprintf(sub, sizeof(sub), "%uP | %s", save.numPlayers, kModeLabels[save.mode % 3]);
    DrawTextCenter({20, 96, 220, 118}, clipArea, &jetbrains_mono_14, kColorWhite, sub);

    DrawFilledRect(kAreaMenuNew, clipArea, kColorPanel, 12, 1, kColorCyan);
    DrawTextCenter(kAreaMenuNew, clipArea, &jetbrains_mono_bold_20, kColorWhite, "NEW GAME");
  } else {
    DrawFilledRect(kAreaMenuPrimary, clipArea, kColorGreenBg, 12, 2, kColorGreen);
    DrawTextCenter(kAreaMenuPrimary, clipArea, &jetbrains_mono_bold_20, kColorGreen, "NEW GAME");
  }

  DrawFilledRect(kAreaMenuBack, clipArea, kColorPanel, 9, 1, kColorBorder);
  DrawTextCenter(kAreaMenuBack, clipArea, &jetbrains_mono_14, kColorMuted, "BACK");
}

void Tabletop::DrawScoreSetup(const lv_area_t* clipArea) {
  DrawTextCenter({10, 6, 230, 32}, clipArea, &jetbrains_mono_bold_20, kColorIndigo, "NEW GAME");

  DrawTextCenter({10, 37, 230, 54}, clipArea, &jetbrains_mono_14, kColorMuted, "PLAYERS");
  for (uint8_t i = 0; i < 4; ++i) {
    const lv_coord_t x1 = static_cast<lv_coord_t>(12 + i * 56);
    const bool sel = (setupPlayers == i + 1);
    DrawFilledRect({x1, 58, static_cast<lv_coord_t>(x1 + 48), 92},
                   clipArea,
                   sel ? kColorCyanBg : kColorPanel,
                   9,
                   sel ? 2 : 1,
                   sel ? kColorCyan : kColorBorder);
    char nbuf[4];
    std::snprintf(nbuf, sizeof(nbuf), "%u", i + 1);
    DrawTextCenter({x1, 58, static_cast<lv_coord_t>(x1 + 48), 92},
                   clipArea,
                   &jetbrains_mono_bold_20,
                   sel ? kColorWhite : kColorMuted,
                   nbuf);
  }

  DrawTextCenter({10, 101, 230, 118}, clipArea, &jetbrains_mono_14, kColorMuted, "MODE");
  for (uint8_t i = 0; i < 3; ++i) {
    const lv_coord_t x1 = static_cast<lv_coord_t>(12 + i * 74);
    const bool sel = (static_cast<uint8_t>(setupMode) == i);
    DrawFilledRect({x1, 122, static_cast<lv_coord_t>(x1 + 68), 162},
                   clipArea,
                   sel ? kColorAmberBg : kColorPanel,
                   9,
                   sel ? 2 : 1,
                   sel ? kColorAmber : kColorBorder);
    DrawTextCenter({x1, 122, static_cast<lv_coord_t>(x1 + 68), 162},
                   clipArea,
                   &jetbrains_mono_14,
                   sel ? kColorAmber : kColorMuted,
                   kModeLabels[i]);
  }

  char sbuf[24];
  std::snprintf(sbuf, sizeof(sbuf), "START (%uP %s)", setupPlayers, kModeLabels[static_cast<uint8_t>(setupMode)]);
  DrawFilledRect(kAreaSetupStart, clipArea, kColorGreenBg, 12, 2, kColorGreen);
  DrawTextCenter(kAreaSetupStart, clipArea, &jetbrains_mono_bold_20, kColorGreen, sbuf);
}

void Tabletop::DrawScoreActive(const lv_area_t* clipArea) {
  char buf[16];
  for (uint8_t i = 0; i < save.numPlayers; ++i) {
    const lv_area_t tab = PlayerTabArea(i, save.numPlayers);
    const bool sel = (i == save.activePlayer);
    const lv_color_t pcol = kPlayerColors[i];
    DrawFilledRect(tab, clipArea, sel ? kColorCyanBg : kColorPanel, 8, sel ? 2 : 1, sel ? pcol : kColorBorder);
    std::snprintf(buf, sizeof(buf), "P%u", i + 1);
    DrawTextCenter({tab.x1, 8, tab.x2, 24}, clipArea, &jetbrains_mono_14, pcol, buf);
    std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(save.scores[i]));
    DrawTextCenter({tab.x1, 22, tab.x2, 40}, clipArea, &jetbrains_mono_14, sel ? kColorWhite : kColorMuted, buf);
  }

  const lv_color_t acol = kPlayerColors[save.activePlayer % 4];
  const bool isUp = (save.mode == 0);
  DrawFilledRect({10, 50, 230, 122}, clipArea, kColorPanel, 12, 2, acol);
  std::snprintf(buf, sizeof(buf), "P%u | %s", save.activePlayer + 1, kModeLabels[save.mode % 3]);
  DrawTextCenter({14, 54, 226, 72}, clipArea, &jetbrains_mono_14, isUp ? kColorGreen : kColorAmber, buf);
  std::snprintf(buf, sizeof(buf), "%d", static_cast<int>(save.scores[save.activePlayer]));
  DrawTextCenter({14, 72, 226, 118}, clipArea, &jetbrains_mono_42, kColorWhite, buf);

  const char* const* labels = isUp ? kUpLabels : kDownLabels;
  const lv_color_t* cols = isUp ? kUpColors : kDownColors;
  for (uint8_t i = 0; i < 8; ++i) {
    const lv_area_t b = DeltaBtnArea(i);
    DrawFilledRect(b, clipArea, kColorPanel, 9, 1, kColorBorder);
    DrawTextCenter(b, clipArea, &jetbrains_mono_14, cols[i], labels[i]);
  }
}
