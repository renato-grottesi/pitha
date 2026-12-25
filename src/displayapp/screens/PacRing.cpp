#include "displayapp/screens/PacRing.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include "displayapp/screens/BentoUi.h"
#include "displayapp/screens/GameMenu.h"

using namespace Pinetime::Applications::Screens;

namespace {
  constexpr const char* kSavePath = "/pacman.dat";
  constexpr uint32_t kSaveMagic = 0x50414352U; // "PACR"

  struct SaveData {
    uint32_t magic;
    uint32_t highScore;
    uint8_t bestLevel;
    uint8_t pad[3];
    uint32_t checksum;
  };

  constexpr int16_t kCx = 120;
  constexpr int16_t kCy = 120;
  constexpr std::array<int16_t, 3> kRingR {102, 76, 50};
  constexpr std::array<int16_t, 3> kPacR {9, 8, 7};
  constexpr int16_t kHubR = 34;
  constexpr int16_t kAngSteps = 24;
  constexpr int16_t kAngQ4Max = kAngSteps * 16; // 384 (0.9375 deg per unit)
  constexpr uint8_t kTotalDots = 48;

  constexpr lv_color_t kWallBlue = LV_COLOR_MAKE(0x2B, 0x6C, 0xFF);
  constexpr lv_color_t kYellow = LV_COLOR_MAKE(0xFF, 0xD4, 0x26);
  constexpr lv_color_t kDotCol = LV_COLOR_MAKE(0xFF, 0xE2, 0x9A);
  constexpr lv_color_t kVulnBlue = LV_COLOR_MAKE(0x3B, 0x82, 0xF6);
  constexpr lv_color_t kGhostRed = LV_COLOR_MAKE(0xFB, 0x56, 0x70);

  // Quarter-wave sine table (0..90 deg in 24 steps, Q14 = +-16384)
  constexpr std::array<int16_t, 25> kSinQ {
    0,     1072,  2139,  3196,  4240,  5266,  6270,  7246,  8192,  9102,  9974,  10803, 11585,
    12318, 12998, 13623, 14189, 14694, 15137, 15515, 15826, 16069, 16244, 16349, 16384,
  };

  int16_t Sin96(int idx) {
    idx %= 96;
    if (idx < 0) {
      idx += 96;
    }
    if (idx <= 24) {
      return kSinQ[idx];
    }
    if (idx <= 48) {
      return kSinQ[48 - idx];
    }
    if (idx <= 72) {
      return static_cast<int16_t>(-kSinQ[idx - 48]);
    }
    return static_cast<int16_t>(-kSinQ[96 - idx]);
  }

  int16_t Cos96(int idx) {
    return Sin96(idx + 24);
  }

  void PolarToXY(int16_t r, int idx96, int16_t& x, int16_t& y) {
    x = static_cast<int16_t>(kCx + ((static_cast<int32_t>(r) * Cos96(idx96)) >> 14));
    y = static_cast<int16_t>(kCy + ((static_cast<int32_t>(r) * Sin96(idx96)) >> 14));
  }

  struct MazeDef {
    uint32_t open01; // open radial gates between ring 0 and ring 1 at slot s
    uint32_t open12; // open radial gates between ring 1 and ring 2 at slot s
    uint32_t block0; // angular spoke blocker between slot s and (s+1)%24 on ring 0
    uint32_t block1; // on ring 1
    uint32_t block2; // on ring 2
  };

  // All 4 layouts verified 72/72 reachable via BFS
  constexpr std::array<MazeDef, 4> kMazes {{
    {0x041041U, 0x208208U, 0x104104U, 0x000000U, 0x000000U}, // LV1: Classic Cardinal
    {0x001001U, 0x040040U, 0x020020U, 0x008008U, 0x000000U}, // LV2: Twin Tunnels
    {0x010101U, 0x101010U, 0x080808U, 0x808080U, 0x000000U}, // LV3: Spiral Offset
    {0x041041U, 0x041041U, 0x104104U, 0x820820U, 0x000200U}, // LV4: Quadrant Vaults
  }};

  const MazeDef& GetMaze(uint8_t lvl) {
    return kMazes[(lvl - 1U) % kMazes.size()];
  }

  uint32_t RingBlockMask(const MazeDef& m, uint8_t r) {
    return (r == 0) ? m.block0 : (r == 1) ? m.block1 : m.block2;
  }

  bool CanMoveAng(const MazeDef& m, uint8_t r, uint8_t s, int8_t dir) {
    const uint8_t edge = (dir > 0) ? s : static_cast<uint8_t>((s + 23U) % 24U);
    return (RingBlockMask(m, r) & (1UL << edge)) == 0U;
  }

  bool CanMoveRadial(const MazeDef& m, uint8_t fromR, uint8_t toR, uint8_t s) {
    if ((fromR == 0 && toR == 1) || (fromR == 1 && toR == 0)) {
      return (m.open01 & (1UL << s)) != 0U;
    }
    if ((fromR == 1 && toR == 2) || (fromR == 2 && toR == 1)) {
      return (m.open12 & (1UL << s)) != 0U;
    }
    return false;
  }

  bool IsPowerSlot(uint8_t s) {
    return (s == 2 || s == 10 || s == 14 || s == 22);
  }

  int8_t DotIndexFor(uint8_t r, uint8_t s) {
    if (r == 0) {
      return static_cast<int8_t>(s);
    }
    if ((s & 1U) != 0U) {
      return -1;
    }
    return static_cast<int8_t>((r == 1 ? 24 : 36) + (s / 2));
  }

  int AngDist(uint8_t a, uint8_t b) {
    int d = std::abs(static_cast<int>(a) - static_cast<int>(b));
    return (d > 12) ? (24 - d) : d;
  }

  int DistMetric(uint8_t r1, uint8_t s1, uint8_t r2, uint8_t s2) {
    return std::abs(static_cast<int>(r1) - static_cast<int>(r2)) * 5 + AngDist(s1, s2);
  }

  void DrawDotRect(int16_t cx, int16_t cy, int16_t r, lv_color_t col, const lv_area_t* clipArea) {
    lv_area_t a {static_cast<lv_coord_t>(cx - r),
                 static_cast<lv_coord_t>(cy - r),
                 static_cast<lv_coord_t>(cx + r),
                 static_cast<lv_coord_t>(cy + r)};
    GameMenu::DrawFilledRect(a, clipArea, col, LV_RADIUS_CIRCLE);
  }

  void DrawDividerArc(int16_t radius, uint32_t openMask, lv_color_t wallCol, const lv_area_t* clipArea) {
    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.color = wallCol;
    dsc.width = 3;
    dsc.round_start = 1;
    dsc.round_end = 1;

    // Each slot spans 15 deg centered at s*15 deg; open gate cuts [s*15 - 10, s*15 + 10]
    for (uint8_t s = 0; s < 24; ++s) {
      const uint16_t c = static_cast<uint16_t>(s * 15);
      const bool open = (openMask & (1UL << s)) != 0U;
      if (open) {
        continue;
      }
      const uint16_t a1 = static_cast<uint16_t>((c + 353U) % 360U);
      const uint16_t a2 = static_cast<uint16_t>((c + 8U) % 360U);
      lv_draw_arc(kCx, kCy, static_cast<uint16_t>(radius), a1, a2, clipArea, &dsc);
    }
  }

  lv_design_res_t DesignCb(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* self = static_cast<PacRing*>(lv_obj_get_user_data(obj));
    if (self == nullptr) {
      return LV_DESIGN_RES_OK;
    }
    return self->OnDesign(clipArea, mode);
  }

  void EventCb(lv_obj_t* obj, lv_event_t event) {
    auto* self = static_cast<PacRing*>(lv_obj_get_user_data(obj));
    if (self != nullptr) {
      self->OnEvent(obj, event);
    }
  }
}

PacRing::PacRing(Controllers::MotionController& motionController,
                 Controllers::MotorController& motorController,
                 System::SystemTask& systemTask,
                 Controllers::FS& filesystem)
  : motionController {motionController}, motorController {motorController}, wakeLock(systemTask), filesystem {filesystem} {
  LoadSave();

  canvasObj = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_pos(canvasObj, 0, 0);
  lv_obj_set_size(canvasObj, 240, 240);
  lv_obj_set_user_data(canvasObj, this);
  lv_obj_set_design_cb(canvasObj, DesignCb);
  lv_obj_set_event_cb(canvasObj, EventCb);
  lv_obj_set_click(canvasObj, true);

  taskRefresh = lv_task_create(RefreshTaskCallback, 50, LV_TASK_PRIO_MID, this);
}

PacRing::~PacRing() {
  if (taskRefresh != nullptr) {
    lv_task_del(taskRefresh);
  }
  if (wakeLocked) {
    wakeLock.Release();
  }
  lv_obj_clean(lv_scr_act());
}

void PacRing::LoadSave() {
  SaveData sd {};
  if (GameMenu::LoadFile(filesystem, kSavePath, &sd, sizeof(sd)) && sd.magic == kSaveMagic &&
      sd.checksum == GameMenu::Checksum(&sd, offsetof(SaveData, checksum))) {
    highScore = sd.highScore;
    bestLevel = std::max<uint8_t>(1, sd.bestLevel);
  }
}

void PacRing::SaveHighScore() {
  if (score <= highScore && level <= bestLevel) {
    return;
  }
  if (score > highScore) {
    highScore = score;
  }
  if (level > bestLevel) {
    bestLevel = level;
  }
  SaveData sd {};
  sd.magic = kSaveMagic;
  sd.highScore = highScore;
  sd.bestLevel = bestLevel;
  sd.checksum = GameMenu::Checksum(&sd, offsetof(SaveData, checksum));
  GameMenu::SaveFile(filesystem, kSavePath, &sd, sizeof(sd));
}

void PacRing::SetMode(Mode m) {
  mode = m;
  const bool needWake = (m == Mode::Playing || m == Mode::LevelClear || m == Mode::Respawn);
  if (needWake && !wakeLocked) {
    wakeLock.Lock();
    wakeLocked = true;
  } else if (!needWake && wakeLocked) {
    wakeLock.Release();
    wakeLocked = false;
  }
  if (canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

void PacRing::RecalibrateTilt() {
  zeroX = motionController.X();
  zeroY = motionController.Y();
  filtX = 0;
  filtY = 0;
}

void PacRing::StartGame() {
  score = 0;
  lives = 3;
  level = 1;
  RecalibrateTilt();
  SetupLevel(1);
  SetMode(Mode::Playing);
}

void PacRing::SetupLevel(uint8_t lvl) {
  level = lvl;
  dotsMask = (1ULL << kTotalDots) - 1ULL;
  dotsLeft = kTotalDots;
  powerTicks = 0;
  powerMaxTicks = static_cast<uint16_t>(std::max<int>(80, 160 - static_cast<int>(lvl - 1U) * 18));
  ghostsEatenCombo = 0;
  popupTicks = 0;
  ResetPositions();
}

void PacRing::ResetPositions() {
  pac = {};
  pac.ring = 0;
  pac.targetRing = 0;
  pac.angQ4 = 12 * 16; // West (9 o'clock)
  pac.dir = 1;
  pac.headingDeg = 72; // Downward tangent
  GetActorXY(pac, pac.prevX, pac.prevY);

  ghosts[0] = {};
  ghosts[0].ring = 1;
  ghosts[0].targetRing = 1;
  ghosts[0].angQ4 = 0; // East
  ghosts[0].dir = -1;
  ghosts[0].headingDeg = 48;
  GetActorXY(ghosts[0], ghosts[0].prevX, ghosts[0].prevY);

  ghosts[1] = {};
  ghosts[1].ring = 2;
  ghosts[1].targetRing = 2;
  ghosts[1].angQ4 = 18 * 16; // North
  ghosts[1].dir = 1;
  ghosts[1].headingDeg = 0;
  GetActorXY(ghosts[1], ghosts[1].prevX, ghosts[1].prevY);
}

void PacRing::GetActorXY(const Actor& a, int16_t& x, int16_t& y) const {
  if (a.targetRing != a.ring) {
    const int16_t r0 = kRingR[a.ring];
    const int16_t r1 = kRingR[a.targetRing];
    const int16_t r = static_cast<int16_t>(r0 + ((static_cast<int32_t>(r1 - r0) * a.radialPct) / 100));
    PolarToXY(r, a.gateSlot * 4, x, y);
  } else {
    PolarToXY(kRingR[a.ring], a.angQ4 >> 2, x, y);
  }
}

void PacRing::InvalidateCircle(int16_t cx, int16_t cy, int16_t r) {
  if (canvasObj == nullptr) {
    return;
  }
  lv_area_t area {static_cast<lv_coord_t>(std::max<int>(0, cx - r)),
                  static_cast<lv_coord_t>(std::max<int>(0, cy - r)),
                  static_cast<lv_coord_t>(std::min<int>(239, cx + r)),
                  static_cast<lv_coord_t>(std::min<int>(239, cy + r))};
  lv_obj_invalidate_area(canvasObj, &area);
}

void PacRing::InvalidateHub() {
  InvalidateCircle(kCx, kCy, kHubR + 2);
}

void PacRing::StepPac() {
  const auto& maze = GetMaze(level);

  const int32_t rx = static_cast<int32_t>(motionController.X()) - zeroX;
  const int32_t ry = static_cast<int32_t>(motionController.Y()) - zeroY;
  filtX = (filtX * 3 + rx) / 4;
  filtY = (filtY * 3 + ry) / 4;

  // Radial slide in progress through an open gate
  if (pac.targetRing != pac.ring) {
    pac.radialPct = static_cast<uint8_t>(std::min<int>(100, pac.radialPct + 25));
    const int outward = (pac.targetRing < pac.ring) ? 1 : -1;
    pac.headingDeg = static_cast<int8_t>((pac.gateSlot * 4 + (outward > 0 ? 0 : 48)) % 96);
    if (pac.radialPct >= 100) {
      pac.ring = pac.targetRing;
      pac.angQ4 = static_cast<int16_t>(pac.gateSlot * 16);
      pac.radialPct = 0;
    }
    return;
  }

  // Project tilt onto local tangent (-sin, cos) and outward radial (cos, sin)
  const int idx96 = pac.angQ4 >> 2;
  const int32_t s = Sin96(idx96);
  const int32_t c = Cos96(idx96);
  // BMA425 on PineTime: tilting right -> +X, tilting down -> -Y (check screen alignment!)
  const int32_t tx = filtX;
  const int32_t ty = -filtY;
  const int32_t fTang = ((-s * tx) + (c * ty)) >> 14;
  const int32_t fRad = ((c * tx) + (s * ty)) >> 14;

  const uint8_t curSlot = static_cast<uint8_t>(((pac.angQ4 + 8) / 16) % 24);
  const int16_t slotCenter = static_cast<int16_t>(curSlot * 16);
  int16_t off = static_cast<int16_t>(pac.angQ4 - slotCenter);
  if (off > 192) {
    off -= 384;
  } else if (off < -192) {
    off += 384;
  }

  // Check radial gate transition when near an open gate
  if (std::abs(fRad) > 170 && std::abs(fRad) * 10 > std::abs(fTang) * 7 && std::abs(off) <= 5) {
    const int dest = static_cast<int>(pac.ring) + (fRad > 0 ? -1 : 1);
    if (dest >= 0 && dest < 3 && CanMoveRadial(maze, pac.ring, static_cast<uint8_t>(dest), curSlot)) {
      pac.targetRing = static_cast<uint8_t>(dest);
      pac.gateSlot = curSlot;
      pac.radialPct = 25;
      pac.angQ4 = slotCenter;
      return;
    }
  }

  // Tangential movement (speed scaled by ring circumference so linear speed feels uniform)
  if (std::abs(fTang) > 110) {
    const int8_t moveDir = (fTang > 0) ? 1 : -1;
    const int mag = std::min<int>(550, std::abs(fTang));
    const int baseStep = (pac.ring == 0) ? 5 : (pac.ring == 1) ? 7 : 10;
    const int step = std::max<int>(3, (baseStep * mag) / 360);

    int next = static_cast<int>(pac.angQ4) + moveDir * step;
    if (!CanMoveAng(maze, pac.ring, curSlot, moveDir)) {
      if ((moveDir > 0 && off >= 0) || (moveDir < 0 && off <= 0) || (moveDir > 0 && next > slotCenter && pac.angQ4 <= slotCenter) ||
          (moveDir < 0 && next < slotCenter && pac.angQ4 >= slotCenter)) {
        next = slotCenter;
      }
    }
    if (next < 0) {
      next += kAngQ4Max;
    } else if (next >= kAngQ4Max) {
      next -= kAngQ4Max;
    }
    pac.angQ4 = static_cast<int16_t>(next);
    pac.dir = moveDir;
    pac.headingDeg = static_cast<int8_t>(((pac.angQ4 >> 2) + (moveDir > 0 ? 24 : 72)) % 96);
  }

  // Eat dot/pellet if passing close to slot center
  const uint8_t eatSlot = static_cast<uint8_t>(((pac.angQ4 + 8) / 16) % 24);
  const int8_t di = DotIndexFor(pac.ring, eatSlot);
  if (di >= 0) {
    const uint64_t bit = 1ULL << static_cast<uint8_t>(di);
    if ((dotsMask & bit) != 0ULL) {
      dotsMask &= ~bit;
      if (dotsLeft > 0) {
        --dotsLeft;
      }
      int16_t dx = 0, dy = 0;
      PolarToXY(kRingR[pac.ring], eatSlot * 4, dx, dy);
      InvalidateCircle(dx, dy, 8);
      if (pac.ring == 0 && IsPowerSlot(eatSlot)) {
        score += 50;
        powerTicks = powerMaxTicks;
        ghostsEatenCombo = 0;
        motorController.RunUiHaptic(24);
      } else {
        score += 10;
      }
      InvalidateHub();

      if (dotsLeft == 0) {
        score += static_cast<uint32_t>(level) * 100U;
        SaveHighScore();
        stateTicks = 28; // ~1.4s celebrate
        motorController.RunUiHaptic(40);
        SetMode(Mode::LevelClear);
      }
    }
  }
}

void PacRing::StepGhost(uint8_t idx) {
  Actor& g = ghosts[idx];
  const auto& maze = GetMaze(level);

  if (g.respawnTicks > 0) {
    if (--g.respawnTicks == 0) {
      const uint8_t pacSlot = static_cast<uint8_t>(((pac.angQ4 + 8) / 16) % 24);
      g.ring = 2;
      g.targetRing = 2;
      g.angQ4 = static_cast<int16_t>(((pacSlot + 12U) % 24U) * 16);
      g.radialPct = 0;
      GetActorXY(g, g.prevX, g.prevY);
      InvalidateCircle(g.prevX, g.prevY, 12);
    }
    return;
  }

  // Ghosts move every few ticks (scaled by level & slowed when vulnerable)
  const int baseStep = (g.ring == 0) ? 3 : (g.ring == 1) ? 4 : 6;
  const int levelBoost = std::min<int>(3, (level - 1) / 2);
  int step = baseStep + levelBoost;
  if (powerTicks > 0) {
    step = std::max<int>(2, (step * 2) / 3);
  }

  if (g.targetRing != g.ring) {
    g.radialPct = static_cast<uint8_t>(std::min<int>(100, g.radialPct + (powerTicks > 0 ? 12 : 18)));
    if (g.radialPct >= 100) {
      g.ring = g.targetRing;
      g.angQ4 = static_cast<int16_t>(g.gateSlot * 16);
      g.radialPct = 0;
    }
    return;
  }

  const uint8_t curSlot = static_cast<uint8_t>((g.angQ4 / 16) % 24);
  const bool atCenter = ((g.angQ4 % 16) == 0);
  if (atCenter) {
    const uint8_t pacSlot = static_cast<uint8_t>(((pac.angQ4 + 8) / 16) % 24);
    uint8_t targetR = pac.ring;
    uint8_t targetS = pacSlot;
    if (idx == 1 && powerTicks == 0) {
      // Ambusher aims 3 steps ahead of Pac-Man's heading
      targetS = static_cast<uint8_t>((pacSlot + 24 + pac.dir * 3) % 24);
    }

    const bool flee = (powerTicks > 0);
    int bestScore = flee ? -9999 : 9999;
    int8_t bestType = 0; // 0=ang+1, 1=ang-1, 2=out, 3=in

    auto eval = [&](int8_t moveType, uint8_t nr, uint8_t ns, bool isReverse) {
      int sc = DistMetric(nr, ns, targetR, targetS);
      if (isReverse) {
        sc += flee ? -2 : 4; // prefer continuing forward unless dead-end
      }
      if ((flee && sc > bestScore) || (!flee && sc < bestScore)) {
        bestScore = sc;
        bestType = moveType;
      }
    };

    if (CanMoveAng(maze, g.ring, curSlot, 1)) {
      eval(0, g.ring, static_cast<uint8_t>((curSlot + 1U) % 24U), g.dir < 0);
    }
    if (CanMoveAng(maze, g.ring, curSlot, -1)) {
      eval(1, g.ring, static_cast<uint8_t>((curSlot + 23U) % 24U), g.dir > 0);
    }
    if (g.ring > 0 && CanMoveRadial(maze, g.ring, static_cast<uint8_t>(g.ring - 1U), curSlot)) {
      eval(2, static_cast<uint8_t>(g.ring - 1U), curSlot, false);
    }
    if (g.ring < 2 && CanMoveRadial(maze, g.ring, static_cast<uint8_t>(g.ring + 1U), curSlot)) {
      eval(3, static_cast<uint8_t>(g.ring + 1U), curSlot, false);
    }

    if (bestType == 2) {
      g.targetRing = static_cast<uint8_t>(g.ring - 1U);
      g.gateSlot = curSlot;
      g.radialPct = 15;
      return;
    }
    if (bestType == 3) {
      g.targetRing = static_cast<uint8_t>(g.ring + 1U);
      g.gateSlot = curSlot;
      g.radialPct = 15;
      return;
    }
    g.dir = (bestType == 0) ? 1 : -1;
  }

  // Advance toward next slot center without overshooting it
  int next = static_cast<int>(g.angQ4) + g.dir * step;
  const int curRem = g.angQ4 % 16;
  if (g.dir > 0 && curRem != 0 && (curRem + step) >= 16) {
    next = (curSlot + 1) * 16;
  } else if (g.dir < 0 && curRem != 0 && (curRem - step) <= 0) {
    next = curSlot * 16;
  }
  if (next < 0) {
    next += kAngQ4Max;
  } else if (next >= kAngQ4Max) {
    next -= kAngQ4Max;
  }
  g.angQ4 = static_cast<int16_t>(next);
  g.headingDeg = static_cast<int8_t>(((g.angQ4 >> 2) + (g.dir > 0 ? 24 : 72)) % 96);
}

void PacRing::CheckCollisions() {
  int16_t px = 0, py = 0;
  GetActorXY(pac, px, py);
  for (uint8_t i = 0; i < 2; ++i) {
    Actor& g = ghosts[i];
    if (g.respawnTicks > 0) {
      continue;
    }
    int16_t gx = 0, gy = 0;
    GetActorXY(g, gx, gy);
    const int dx = std::abs(px - gx);
    const int dy = std::abs(py - gy);
    if (dx <= 12 && dy <= 12 && (dx * dx + dy * dy) <= 144) {
      if (powerTicks > 0) {
        ++ghostsEatenCombo;
        popupVal = static_cast<uint16_t>(ghostsEatenCombo * 200U);
        score += popupVal;
        popupX = gx;
        popupY = gy;
        popupTicks = 18;
        g.respawnTicks = 50; // 2.5s
        InvalidateCircle(gx, gy, 18);
        InvalidateHub();
        motorController.RunUiHaptic(32);
      } else {
        if (lives > 0) {
          --lives;
        }
        motorController.RunUiHaptic(60);
        SaveHighScore();
        if (lives == 0) {
          stateTicks = 10; // tap debounce
          SetMode(Mode::GameOver);
        } else {
          stateTicks = 24; // 1.2s freeze before reset
          SetMode(Mode::Respawn);
        }
        return;
      }
    }
  }
}

void PacRing::StepPlaying() {
  int16_t oldPx = pac.prevX, oldPy = pac.prevY;
  int16_t oldGx[2] = {ghosts[0].prevX, ghosts[1].prevX};
  int16_t oldGy[2] = {ghosts[0].prevY, ghosts[1].prevY};

  if (powerTicks > 0) {
    --powerTicks;
    if ((powerTicks % 4) == 0 || powerTicks == 0) {
      InvalidateHub();
    }
  }
  if (popupTicks > 0) {
    if (--popupTicks == 0) {
      InvalidateCircle(popupX, popupY, 22);
    }
  }

  // Blink power pellets cleanly every 4 ticks
  if ((animTicks & 3U) == 0U) {
    for (uint8_t s : {2U, 10U, 14U, 22U}) {
      if ((dotsMask & (1ULL << s)) != 0ULL) {
        int16_t px = 0, py = 0;
        PolarToXY(kRingR[0], s * 4, px, py);
        InvalidateCircle(px, py, 7);
      }
    }
  }

  StepPac();
  if (mode != Mode::Playing) {
    return;
  }
  StepGhost(0);
  StepGhost(1);
  CheckCollisions();
  if (mode != Mode::Playing) {
    return;
  }

  int16_t newPx = 0, newPy = 0;
  GetActorXY(pac, newPx, newPy);
  InvalidateCircle(oldPx, oldPy, 12);
  InvalidateCircle(newPx, newPy, 12);
  pac.prevX = newPx;
  pac.prevY = newPy;

  for (uint8_t i = 0; i < 2; ++i) {
    if (ghosts[i].respawnTicks > 0) {
      continue;
    }
    int16_t gx = 0, gy = 0;
    GetActorXY(ghosts[i], gx, gy);
    InvalidateCircle(oldGx[i], oldGy[i], 12);
    InvalidateCircle(gx, gy, 12);
    ghosts[i].prevX = gx;
    ghosts[i].prevY = gy;
  }
}

void PacRing::Refresh() {
  ++animTicks;
  if (mode == Mode::Playing) {
    StepPlaying();
  } else if (mode == Mode::LevelClear) {
    if (stateTicks > 0) {
      --stateTicks;
      if ((stateTicks % 4) == 0 && canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
    } else {
      SetupLevel(static_cast<uint8_t>(level + 1U));
      SetMode(Mode::Playing);
    }
  } else if (mode == Mode::Respawn) {
    if (stateTicks > 0) {
      --stateTicks;
    } else {
      ResetPositions();
      SetMode(Mode::Playing);
    }
  } else if (mode == Mode::GameOver && stateTicks > 0) {
    --stateTicks;
  }
}

bool PacRing::OnButtonPushed() {
  if (mode == Mode::Playing || mode == Mode::Paused) {
    SaveHighScore();
    SetMode(Mode::Menu);
    return true;
  }
  return false;
}

void PacRing::OnEvent(lv_obj_t* /*obj*/, lv_event_t event) {
  if (event != LV_EVENT_CLICKED) {
    return;
  }
  lv_point_t pt {};
  if (lv_indev_get_act() != nullptr) {
    lv_indev_get_point(lv_indev_get_act(), &pt);
  }
  if (mode == Mode::Menu) {
    if (GameMenu::HitTestMainMenu(pt.x, pt.y, false) == GameMenu::MenuAction::NewGame) {
      motorController.RunUiHaptic(14);
      StartGame();
    }
  } else if (mode == Mode::Playing) {
    const int dx = pt.x - kCx;
    const int dy = pt.y - kCy;
    if (dx * dx + dy * dy <= (kHubR + 10) * (kHubR + 10)) {
      motorController.RunUiHaptic(14);
      SetMode(Mode::Paused);
    }
  } else if (mode == Mode::Paused) {
    RecalibrateTilt();
    motorController.RunUiHaptic(14);
    SetMode(Mode::Playing);
  } else if (mode == Mode::GameOver && stateTicks == 0) {
    motorController.RunUiHaptic(14);
    StartGame();
  }
}

void PacRing::DrawMaze(const lv_area_t* clipArea) const {
  const auto& maze = GetMaze(level);
  const lv_color_t wallCol = (mode == Mode::LevelClear && (stateTicks & 4U) != 0U) ? BentoUi::kGreen : kWallBlue;

  lv_draw_line_dsc_t dsc;
  lv_draw_line_dsc_init(&dsc);
  dsc.color = wallCol;
  dsc.width = 4;
  dsc.round_start = 1;
  dsc.round_end = 1;
  lv_draw_arc(kCx, kCy, 115, 0, 360, clipArea, &dsc);

  DrawDividerArc(89, maze.open01, wallCol, clipArea);
  DrawDividerArc(63, maze.open12, wallCol, clipArea);

  dsc.width = 3;
  lv_draw_arc(kCx, kCy, 37, 0, 360, clipArea, &dsc);

  // Radial spoke blockers inside lanes
  for (uint8_t r = 0; r < 3; ++r) {
    const uint32_t bm = RingBlockMask(maze, r);
    const int16_t ri = (r == 0) ? 89 : (r == 1) ? 63 : 37;
    const int16_t ro = (r == 0) ? 115 : (r == 1) ? 89 : 63;
    for (uint8_t s = 0; s < 24; ++s) {
      if ((bm & (1UL << s)) == 0U) {
        continue;
      }
      int16_t x1 = 0, y1 = 0, x2 = 0, y2 = 0;
      const int idx96 = s * 4 + 2; // midpoint between s and s+1
      PolarToXY(ri, idx96, x1, y1);
      PolarToXY(ro, idx96, x2, y2);
      lv_point_t p1 {x1, y1};
      lv_point_t p2 {x2, y2};
      lv_draw_line(&p1, &p2, clipArea, &dsc);
    }
  }
}

void PacRing::DrawDots(const lv_area_t* clipArea) const {
  const bool pulse = ((animTicks & 4U) != 0U);
  for (uint8_t r = 0; r < 3; ++r) {
    const uint8_t step = (r == 0) ? 1 : 2;
    for (uint8_t s = 0; s < 24; s = static_cast<uint8_t>(s + step)) {
      const int8_t di = DotIndexFor(r, s);
      if (di < 0 || (dotsMask & (1ULL << static_cast<uint8_t>(di))) == 0ULL) {
        continue;
      }
      int16_t x = 0, y = 0;
      PolarToXY(kRingR[r], s * 4, x, y);
      if (r == 0 && IsPowerSlot(s)) {
        DrawDotRect(x, y, pulse ? 6 : 4, BentoUi::kAmber, clipArea);
        DrawDotRect(x, y, 2, LV_COLOR_WHITE, clipArea);
      } else {
        DrawDotRect(x, y, 2, kDotCol, clipArea);
      }
    }
  }
}

void PacRing::DrawHub(const lv_area_t* clipArea) const {
  DrawDotRect(kCx, kCy, kHubR, BentoUi::kBarBg, clipArea);

  lv_draw_line_dsc_t dsc;
  lv_draw_line_dsc_init(&dsc);
  dsc.color = BentoUi::kBarBorder;
  dsc.width = 2;
  lv_draw_arc(kCx, kCy, kHubR, 0, 360, clipArea, &dsc);

  // Dot-clear progress arc
  const uint16_t eaten = static_cast<uint16_t>(kTotalDots - dotsLeft);
  if (eaten > 0) {
    const uint16_t deg = static_cast<uint16_t>((eaten * 360U) / kTotalDots);
    dsc.color = (powerTicks > 0) ? BentoUi::kAmber : BentoUi::kCyan;
    dsc.width = 3;
    if (deg >= 360U) {
      lv_draw_arc(kCx, kCy, kHubR - 2, 0, 360, clipArea, &dsc);
    } else {
      lv_draw_arc(kCx, kCy, kHubR - 2, 270, static_cast<uint16_t>((270U + deg) % 360U), clipArea, &dsc);
    }
  }

  // Power-pellet countdown ring
  if (powerTicks > 0 && powerMaxTicks > 0) {
    const uint16_t deg = static_cast<uint16_t>((static_cast<uint32_t>(powerTicks) * 360U) / powerMaxTicks);
    dsc.color = kYellow;
    dsc.width = 2;
    if (deg >= 360U) {
      lv_draw_arc(kCx, kCy, kHubR - 6, 0, 360, clipArea, &dsc);
    } else {
      lv_draw_arc(kCx, kCy, kHubR - 6, 270, static_cast<uint16_t>((270U + deg) % 360U), clipArea, &dsc);
    }
  }

  char buf[10];
  std::snprintf(buf, sizeof(buf), "%lu", static_cast<unsigned long>(score));
  GameMenu::DrawTextCenter({kCx - 30, kCy - 18, kCx + 30, kCy + 4}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, buf);

  // Mini yellow Pac life dots
  for (uint8_t i = 0; i < lives; ++i) {
    const int16_t lx = static_cast<int16_t>(kCx + (static_cast<int>(i) - 1) * 11);
    DrawDotRect(lx, kCy + 13, 3, kYellow, clipArea);
  }
}

void PacRing::DrawPac(const lv_area_t* clipArea) const {
  int16_t x = 0, y = 0;
  GetActorXY(pac, x, y);
  const int16_t r = kPacR[pac.targetRing != pac.ring ? pac.ring : pac.ring];
  DrawDotRect(x, y, r, kYellow, clipArea);

  // Animated mouth wedge (dark triangle cut along movement heading)
  const bool mouthOpen = ((animTicks & 2U) != 0U) || mode != Mode::Playing;
  if (mouthOpen) {
    const int h = pac.headingDeg;
    const int16_t mx1 = static_cast<int16_t>(x + (((r + 2) * Cos96(h - 9)) >> 14));
    const int16_t my1 = static_cast<int16_t>(y + (((r + 2) * Sin96(h - 9)) >> 14));
    const int16_t mx2 = static_cast<int16_t>(x + (((r + 2) * Cos96(h + 9)) >> 14));
    const int16_t my2 = static_cast<int16_t>(y + (((r + 2) * Sin96(h + 9)) >> 14));
    lv_point_t tri[3] = {{x, y}, {mx1, my1}, {mx2, my2}};
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = BentoUi::kScreenBg;
    dsc.bg_opa = LV_OPA_COVER;
    lv_draw_triangle(tri, clipArea, &dsc);
  }
}

void PacRing::DrawGhost(const lv_area_t* clipArea, const Actor& g, uint8_t idx) const {
  if (g.respawnTicks > 0) {
    return;
  }
  int16_t x = 0, y = 0;
  GetActorXY(g, x, y);
  const int16_t r = (g.ring == 2) ? 7 : 8;
  const bool vuln = (powerTicks > 0);
  const bool flash = vuln && (powerTicks < 40) && ((animTicks & 2U) != 0U);
  const lv_color_t body = vuln ? (flash ? LV_COLOR_WHITE : kVulnBlue) : (idx == 0 ? kGhostRed : BentoUi::kIndigo);

  // Rounded dome + rectangular skirt
  DrawDotRect(x, y - 1, r, body, clipArea);
  lv_area_t skirt {static_cast<lv_coord_t>(x - r),
                   static_cast<lv_coord_t>(y - 1),
                   static_cast<lv_coord_t>(x + r),
                   static_cast<lv_coord_t>(y + r - 1)};
  GameMenu::DrawFilledRect(skirt, clipArea, body, 2);

  // Eyes
  const lv_color_t eyeCol = vuln ? (flash ? kGhostRed : LV_COLOR_WHITE) : LV_COLOR_WHITE;
  const int16_t es = vuln ? 1 : 2;
  DrawDotRect(x - 3, y - 2, es, eyeCol, clipArea);
  DrawDotRect(x + 3, y - 2, es, eyeCol, clipArea);
  if (!vuln) {
    DrawDotRect(x - 3, y - 2, 1, BentoUi::kScreenBg, clipArea);
    DrawDotRect(x + 3, y - 2, 1, BentoUi::kScreenBg, clipArea);
  }
}

void PacRing::DrawOverlay(const lv_area_t* clipArea) const {
  if (mode == Mode::Paused) {
    GameMenu::DrawFilledRect({56, 86, 184, 154}, clipArea, BentoUi::kBarBg, 14, 2, BentoUi::kCyan);
    GameMenu::DrawTextCenter({56, 94, 184, 120}, clipArea, &jetbrains_mono_bold_20, BentoUi::kCyan, "PAUSED");
    GameMenu::DrawTextCenter({56, 124, 184, 146}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, "Tap to zero");
  } else if (mode == Mode::GameOver) {
    GameMenu::DrawFilledRect({36, 62, 204, 182}, clipArea, BentoUi::kBarBg, 16, 2, kGhostRed);
    GameMenu::DrawTextCenter({36, 70, 204, 98}, clipArea, &jetbrains_mono_bold_20, kGhostRed, "GAME OVER");
    char b1[24];
    std::snprintf(b1, sizeof(b1), "SC:%lu LV:%u", static_cast<unsigned long>(score), static_cast<unsigned>(level));
    GameMenu::DrawTextCenter({36, 104, 204, 124}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, b1);
    std::snprintf(b1, sizeof(b1), "BEST: %lu", static_cast<unsigned long>(highScore));
    GameMenu::DrawTextCenter({36, 126, 204, 146}, clipArea, &jetbrains_mono_14, BentoUi::kCyan, b1);
    GameMenu::DrawFilledRect({64, 150, 176, 174}, clipArea, BentoUi::kGreenBg, 8, 1, BentoUi::kGreen);
    GameMenu::DrawTextCenter({64, 150, 176, 174}, clipArea, &jetbrains_mono_14, BentoUi::kGreen, "TAP TO PLAY");
  }
}

lv_design_res_t PacRing::OnDesign(const lv_area_t* clipArea, lv_design_mode_t modeIn) {
  if (modeIn != LV_DESIGN_DRAW_MAIN) {
    return LV_DESIGN_RES_OK;
  }

  if (mode == Mode::Menu) {
    char sub[24];
    std::snprintf(sub, sizeof(sub), "BEST LV %u | TILT", static_cast<unsigned>(bestLevel));
    GameMenu::DrawMainMenu(clipArea, "PAC-RING", sub, false, nullptr, highScore);
    return LV_DESIGN_RES_OK;
  }

  GameMenu::DrawFilledRect({0, 0, 239, 239}, clipArea, BentoUi::kScreenBg, 0);
  DrawMaze(clipArea);
  DrawDots(clipArea);
  DrawHub(clipArea);
  DrawPac(clipArea);
  DrawGhost(clipArea, ghosts[0], 0);
  DrawGhost(clipArea, ghosts[1], 1);

  if (popupTicks > 0) {
    char pop[8];
    std::snprintf(pop, sizeof(pop), "+%u", static_cast<unsigned>(popupVal));
    GameMenu::DrawTextCenter({static_cast<lv_coord_t>(popupX - 24),
                              static_cast<lv_coord_t>(popupY - 10),
                              static_cast<lv_coord_t>(popupX + 24),
                              static_cast<lv_coord_t>(popupY + 10)},
                             clipArea,
                             &jetbrains_mono_14,
                             kYellow,
                             pop);
  }

  DrawOverlay(clipArea);
  return LV_DESIGN_RES_OK;
}
