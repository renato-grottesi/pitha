#include "displayapp/screens/Dino.h"
#include <algorithm>
#include <cstdio>
#include "displayapp/screens/GameMenu.h"

using namespace Pinetime::Applications::Screens;

namespace {
  constexpr const char* kSavePath = "/dino.dat";
  constexpr uint32_t kSaveMagic = 0x44494E4FU; // "DINO"

  struct SaveData {
    uint32_t magic;
    uint32_t highScore;
    uint32_t checksum;
  };

  constexpr int16_t kGroundY = 166;
  constexpr int16_t kDinoX = 28;
  constexpr int16_t kStandW = 24;
  constexpr int16_t kStandH = 28;
  constexpr int16_t kDuckW = 36;
  constexpr int16_t kDuckH = 18;
  constexpr int16_t kGroundBottom = kGroundY;
  constexpr lv_color_t kGray = LV_COLOR_MAKE(0x70, 0x70, 0x70);
  constexpr lv_color_t kDim = LV_COLOR_MAKE(0x40, 0x40, 0x40);

  // Standing T-Rex (12x14 at 2px scale = 24x28, verified pixel art)
  constexpr std::array<uint16_t, 14> kDinoStandA {{
    0x3E, 0x7F, 0x6F, 0x7F, 0x7C, 0x7F, 0x8F4, 0xDF8, 0xFF0, 0x7E0, 0x3C0, 0x360, 0x220, 0x330,
  }};
  constexpr std::array<uint16_t, 14> kDinoStandB {{
    0x3E, 0x7F, 0x6F, 0x7F, 0x7C, 0x7F, 0x8F4, 0xDF8, 0xFF0, 0x7E0, 0x3C0, 0x360, 0x240, 0x300,
  }};
  constexpr std::array<uint16_t, 14> kDinoDead {{
    0x3E, 0x7F, 0x57, 0x7F, 0x7C, 0x7F, 0x8F4, 0xDF8, 0xFF0, 0x7E0, 0x3C0, 0x360, 0x220, 0x220,
  }};

  // Ducking T-Rex (18x9 at 2px scale = 36x18)
  constexpr std::array<uint32_t, 9> kDinoDuckA {{
    0x1F, 0x3F, 0x20037, 0x37FFF, 0x1FFFE, 0xFFFC, 0x7F80, 0x3300, 0x3B80,
  }};
  constexpr std::array<uint32_t, 9> kDinoDuckB {{
    0x1F, 0x3F, 0x20037, 0x37FFF, 0x1FFFE, 0xFFFC, 0x7F80, 0x3100, 0x3980,
  }};

  // Small Cactus (7x11 at 2px scale = 14x22)
  constexpr std::array<uint8_t, 11> kCactusSmall {{
    0x8, 0x8, 0x2A, 0x2A, 0x3A, 0x1E, 0x8, 0x8, 0x8, 0x8, 0x8,
  }};
  // Tall Cactus (8x16 at 2px scale = 16x32)
  constexpr std::array<uint8_t, 16> kCactusTall {{
    0x18, 0x18, 0x58, 0x5A, 0x5A, 0x7A, 0x1E, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18,
  }};

  // Pterodactyl facing left, wings up / down (14x9 at 2px scale = 28x18)
  constexpr std::array<uint16_t, 9> kBirdUp {{
    0x180, 0xC0, 0x60, 0x11E0, 0x3BFC, 0x1FFE, 0xFF8, 0x3E0, 0x0,
  }};
  constexpr std::array<uint16_t, 9> kBirdDown {{
    0x0, 0x3E0, 0x13FC, 0x3BFF, 0x1FFC, 0x7C0, 0x1C0, 0xC0, 0x40,
  }};

  template <typename RowT, size_t Rows>
  void DrawBitmap(int16_t ox, int16_t oy, int16_t wBits, const std::array<RowT, Rows>& rows, lv_color_t col, const lv_area_t* clipArea) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = col;
    dsc.bg_opa = LV_OPA_COVER;

    for (size_t r = 0; r < Rows; ++r) {
      const uint32_t bits = static_cast<uint32_t>(rows[r]);
      int16_t runStart = -1;
      for (int16_t c = 0; c <= wBits; ++c) {
        const bool on = (c < wBits) && ((bits & (1UL << static_cast<uint32_t>(wBits - 1 - c))) != 0U);
        if (on && runStart < 0) {
          runStart = c;
        } else if (!on && runStart >= 0) {
          const lv_area_t a {static_cast<lv_coord_t>(ox + runStart * 2),
                             static_cast<lv_coord_t>(oy + static_cast<int16_t>(r) * 2),
                             static_cast<lv_coord_t>(ox + c * 2 - 1),
                             static_cast<lv_coord_t>(oy + static_cast<int16_t>(r) * 2 + 1)};
          lv_draw_rect(&a, clipArea, &dsc);
          runStart = -1;
        }
      }
    }
  }

  lv_design_res_t DesignCb(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* self = static_cast<Dino*>(lv_obj_get_user_data(obj));
    if (self == nullptr) {
      return LV_DESIGN_RES_OK;
    }
    return self->OnDesign(clipArea, mode);
  }

  void EventCb(lv_obj_t* obj, lv_event_t event) {
    auto* self = static_cast<Dino*>(lv_obj_get_user_data(obj));
    if (self != nullptr) {
      self->OnEvent(obj, event);
    }
  }
}

Dino::Dino(Controllers::MotorController& motorController, System::SystemTask& systemTask, Controllers::FS& filesystem)
  : motorController {motorController}, wakeLock(systemTask), filesystem {filesystem} {
  LoadSave();
  ResetRun();

  canvasObj = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_pos(canvasObj, 0, 0);
  lv_obj_set_size(canvasObj, 240, 240);
  lv_obj_set_user_data(canvasObj, this);
  lv_obj_set_design_cb(canvasObj, DesignCb);
  lv_obj_set_event_cb(canvasObj, EventCb);
  lv_obj_set_click(canvasObj, true);

  taskRefresh = lv_task_create(RefreshTaskCallback, 40, LV_TASK_PRIO_MID, this);
}

Dino::~Dino() {
  if (taskRefresh != nullptr) {
    lv_task_del(taskRefresh);
  }
  if (wakeLocked) {
    wakeLock.Release();
  }
  lv_obj_clean(lv_scr_act());
}

void Dino::LoadSave() {
  SaveData sd {};
  if (GameMenu::LoadFile(filesystem, kSavePath, &sd, sizeof(sd)) && sd.magic == kSaveMagic &&
      sd.checksum == GameMenu::Checksum(&sd, offsetof(SaveData, checksum))) {
    highScore = sd.highScore;
  }
}

void Dino::SaveHighScore() {
  if (score <= highScore) {
    return;
  }
  highScore = score;
  SaveData sd {};
  sd.magic = kSaveMagic;
  sd.highScore = highScore;
  sd.checksum = GameMenu::Checksum(&sd, offsetof(SaveData, checksum));
  GameMenu::SaveFile(filesystem, kSavePath, &sd, sizeof(sd));
}

uint32_t Dino::NextRand() {
  rng = rng * 1664525U + 1013904223U;
  return rng;
}

void Dino::SetMode(Mode m) {
  mode = m;
  const bool needWake = (m == Mode::Playing);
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

void Dino::ResetRun() {
  score = 0;
  scoreAccum = 0;
  lastMilestone = 0;
  flashTicks = 0;
  jumpHeld = false;
  duckHeld = false;
  jumpJustStarted = false;
  isDucking = false;
  onGround = true;
  jumpHoldTicks = 0;
  swipeDuckTicks = 0;
  dinoYQ4 = static_cast<int16_t>((kGroundBottom - kStandH) * 16);
  dinoVyQ4 = 0;
  prevDinoY = static_cast<int16_t>(dinoYQ4 >> 4);
  prevDinoW = kStandW;
  prevDinoH = kStandH;
  prevDucking = false;
  groundScroll = 0;
  waveCount = 0;

  clouds[0] = {54, 54, 48};
  clouds[1] = {184, 184, 72};

  for (auto& o : obstacles) {
    o = {};
  }
  SpawnNextWave(260);
}

void Dino::StartRun() {
  ResetRun();
  motorController.RunUiHaptic(14);
  SetMode(Mode::Playing);
}

void Dino::AddObstacle(ObsType type, int16_t x, int16_t yOffsetFromGround) {
  for (auto& o : obstacles) {
    if (o.type != ObsType::None) {
      continue;
    }
    o.type = type;
    o.x = x;
    o.prevX = x;
    switch (type) {
      case ObsType::SmallCactus:
        o.w = 14;
        o.h = 22;
        o.y = static_cast<int16_t>(kGroundBottom - o.h);
        break;
      case ObsType::TallCactus:
        o.w = 16;
        o.h = 32;
        o.y = static_cast<int16_t>(kGroundBottom - o.h);
        break;
      case ObsType::DoubleCactus:
        o.w = 28;
        o.h = 22;
        o.y = static_cast<int16_t>(kGroundBottom - o.h);
        break;
      case ObsType::BirdLow:
        o.w = 28;
        o.h = 18;
        o.y = static_cast<int16_t>(kGroundBottom - (yOffsetFromGround > 0 ? yOffsetFromGround : 36));
        break;
      case ObsType::BirdHigh:
        o.w = 28;
        o.h = 18;
        o.y = static_cast<int16_t>(kGroundBottom - (yOffsetFromGround > 0 ? yOffsetFromGround : 68));
        break;
      default:
        break;
    }
    return;
  }
}

void Dino::SpawnNextWave(int16_t startX) {
  const int16_t speedPx = static_cast<int16_t>(std::min<uint32_t>(10U, 4U + (score / 180U)));
  const int16_t tightGap = static_cast<int16_t>(78 + speedPx * 5);

  uint8_t wave = 0;
  if (waveCount == 0) {
    wave = 0; // warm-up single cactus
  } else if (waveCount == 1) {
    wave = 2; // introduce MUST-DUCK twin-bird gate right away!
  } else {
    wave = static_cast<uint8_t>((NextRand() >> 16) % (score >= 40U ? 7U : 4U));
  }
  ++waveCount;
  nextWaveGap = static_cast<int16_t>(112 + speedPx * 8 + ((NextRand() >> 16) % 72U));

  switch (wave) {
    case 0: // Crisp single hop
      AddObstacle(ObsType::SmallCactus, startX);
      break;
    case 1: // Wide double or tall cactus (held jump)
      AddObstacle(((NextRand() >> 16) & 1U) != 0U ? ObsType::TallCactus : ObsType::DoubleCactus, startX);
      break;
    case 2: // Stacked Twin-Bird Gate (MUST DUCK: cannot walk under or jump over!)
      AddObstacle(ObsType::BirdLow, startX, 36);
      AddObstacle(ObsType::BirdHigh, startX, 68);
      break;
    case 3: // Bird -> Tree (duck, then quick hop!)
      AddObstacle(ObsType::BirdLow, startX, 36);
      AddObstacle(ObsType::BirdHigh, startX, 68);
      AddObstacle(ObsType::SmallCactus, static_cast<int16_t>(startX + tightGap));
      break;
    case 4: // Tree -> Bird -> Tree (hop, fast-drop duck, hop!)
      AddObstacle(ObsType::SmallCactus, startX);
      AddObstacle(ObsType::BirdLow, static_cast<int16_t>(startX + tightGap), 36);
      AddObstacle(ObsType::BirdHigh, static_cast<int16_t>(startX + tightGap), 68);
      AddObstacle(ObsType::SmallCactus, static_cast<int16_t>(startX + tightGap * 2 + 8));
      break;
    case 5: // Geometry Dash short-hop gate (cactus + high ceiling bird: quick tap ONLY!)
      AddObstacle(ObsType::SmallCactus, startX);
      AddObstacle(ObsType::BirdHigh, static_cast<int16_t>(startX - 7), 96);
      break;
    default: // Rhythm double hop (small -> tall)
      AddObstacle(ObsType::SmallCactus, startX);
      AddObstacle(ObsType::TallCactus, static_cast<int16_t>(startX + tightGap));
      break;
  }
}

void Dino::InvalidateBox(int16_t x, int16_t y, int16_t w, int16_t h) {
  if (canvasObj == nullptr || x > 239 || x + w < 0) {
    return;
  }
  lv_area_t a {static_cast<lv_coord_t>(std::max<int>(0, x)),
               static_cast<lv_coord_t>(std::max<int>(0, y)),
               static_cast<lv_coord_t>(std::min<int>(239, x + w)),
               static_cast<lv_coord_t>(std::min<int>(239, y + h))};
  lv_obj_invalidate_area(canvasObj, &a);
}

bool Dino::CheckHit(const Obstacle& o) const {
  if (o.type == ObsType::None) {
    return false;
  }
  const int16_t dw = isDucking ? kDuckW : kStandW;
  const int16_t dh = isDucking ? kDuckH : kStandH;
  const int16_t dy = static_cast<int16_t>(dinoYQ4 >> 4);

  // Forgiving inner hitboxes (+3 px inset) so near-misses feel awesome
  const int16_t dx1 = kDinoX + 4;
  const int16_t dx2 = static_cast<int16_t>(kDinoX + dw - 5);
  const int16_t dy1 = static_cast<int16_t>(dy + 3);
  const int16_t dy2 = static_cast<int16_t>(dy + dh - 2);

  const int16_t ox1 = static_cast<int16_t>(o.x + 2);
  const int16_t ox2 = static_cast<int16_t>(o.x + o.w - 3);
  const int16_t oy1 = static_cast<int16_t>(o.y + 2);
  const int16_t oy2 = static_cast<int16_t>(o.y + o.h - 2);

  return (dx1 <= ox2 && dx2 >= ox1 && dy1 <= oy2 && dy2 >= oy1);
}

void Dino::StepPhysics() {
  // Speed ramps smoothly 4 -> 10 px/tick
  const int16_t speedPx = static_cast<int16_t>(std::min<uint32_t>(10U, 4U + (score / 180U)));

  // Score ticks up proportionally to speed
  scoreAccum += static_cast<uint32_t>(speedPx);
  if (scoreAccum >= 8U) {
    const uint32_t prevScore = score;
    score += scoreAccum / 8U;
    scoreAccum %= 8U;
    if ((score / 100U) > (prevScore / 100U)) {
      lastMilestone = static_cast<uint16_t>(score / 100U);
      flashTicks = 10;
      motorController.RunUiHaptic(18);
    }
    InvalidateBox(4, 4, 232, 24);
  }
  if (flashTicks > 0) {
    --flashTicks;
    if ((flashTicks & 1U) == 0U) {
      InvalidateBox(4, 4, 232, 24);
    }
  }

  // Ground scroll + pebbles
  groundScroll = static_cast<uint16_t>((groundScroll + speedPx) % 240U);
  InvalidateBox(0, kGroundY, 240, 12);

  // Clouds (slow parallax)
  if ((animTicks & 1U) == 0U) {
    for (auto& c : clouds) {
      c.prevX = c.x;
      --c.x;
      if (c.x < -30) {
        c.x = 248;
      }
      InvalidateBox(c.prevX, c.y, 28, 10);
      InvalidateBox(c.x, c.y, 28, 10);
    }
  }

  // Jump / variable hold height / duck / fast-drop
  const bool wantDuck = duckHeld || (swipeDuckTicks > 0);
  if (swipeDuckTicks > 0) {
    --swipeDuckTicks;
  }
  if (onGround) {
    if (jumpHeld || jumpJustStarted) {
      onGround = false;
      isDucking = false;
      swipeDuckTicks = 0;
      jumpHoldTicks = 7; // up to ~280 ms variable jump boost
      dinoVyQ4 = -160;   // crisp initial launch (38.5 px tap -> 77 px hold)
      motorController.RunUiHaptic(10);
    } else {
      isDucking = wantDuck;
    }
  } else {
    isDucking = wantDuck;
    if (wantDuck) {
      // Chrome-style snappy fast drop for Tree->Bird->Tree combos
      dinoVyQ4 = static_cast<int16_t>(std::max<int>(dinoVyQ4 + 54, 176));
      jumpHoldTicks = 0;
    } else if (jumpHeld && jumpHoldTicks > 0) {
      // Reduced gravity while top half stays pressed -> higher jump!
      dinoVyQ4 = static_cast<int16_t>(dinoVyQ4 + 8);
      --jumpHoldTicks;
    } else {
      dinoVyQ4 = static_cast<int16_t>(dinoVyQ4 + 24);
      jumpHoldTicks = 0;
    }
  }
  jumpJustStarted = false;

  const int16_t curH = isDucking ? kDuckH : kStandH;
  const int16_t curW = isDucking ? kDuckW : kStandW;
  const int16_t groundTopQ4 = static_cast<int16_t>((kGroundBottom - curH) * 16);

  if (!onGround) {
    dinoYQ4 = static_cast<int16_t>(dinoYQ4 + dinoVyQ4);
    if (dinoYQ4 >= groundTopQ4) {
      dinoYQ4 = groundTopQ4;
      dinoVyQ4 = 0;
      onGround = true;
    }
  } else {
    dinoYQ4 = groundTopQ4;
  }

  const int16_t curY = static_cast<int16_t>(dinoYQ4 >> 4);
  InvalidateBox(kDinoX - 1, prevDinoY - 1, prevDinoW + 2, prevDinoH + 2);
  InvalidateBox(kDinoX - 1, curY - 1, curW + 2, curH + 2);
  prevDinoY = curY;
  prevDinoW = curW;
  prevDinoH = curH;
  prevDucking = isDucking;

  // Move obstacles & spawn next combo wave once rightmost obstacle leaves a fair gap
  int16_t maxRight = -100;
  for (auto& o : obstacles) {
    if (o.type == ObsType::None) {
      continue;
    }
    o.prevX = o.x;
    o.x = static_cast<int16_t>(o.x - speedPx);
    InvalidateBox(o.prevX - 1, o.y - 1, o.w + 2, o.h + 2);
    InvalidateBox(o.x - 1, o.y - 1, o.w + 2, o.h + 2);

    if (CheckHit(o)) {
      SaveHighScore();
      debounceTicks = 12; // ~0.48s so holding jump/duck won't skip Game Over
      motorController.RunUiHaptic(55);
      SetMode(Mode::GameOver);
      return;
    }

    if (o.x + o.w < -8) {
      o.type = ObsType::None;
    } else if (o.x + o.w > maxRight) {
      maxRight = static_cast<int16_t>(o.x + o.w);
    }
  }

  if (maxRight < (240 - nextWaveGap)) {
    SpawnNextWave(244);
  }
}

void Dino::Refresh() {
  ++animTicks;
  if (mode == Mode::Playing) {
    StepPhysics();
  } else if (mode == Mode::GameOver && debounceTicks > 0) {
    --debounceTicks;
  }
}

bool Dino::OnButtonPushed() {
  if (mode == Mode::Playing) {
    SaveHighScore();
    SetMode(Mode::Ready);
    return true;
  }
  return false;
}

bool Dino::OnTouchEvent(TouchEvents event) {
  if (event == TouchEvents::SwipeDown) {
    if (mode == Mode::Playing) {
      swipeDuckTicks = 4;
      if (!onGround) {
        dinoVyQ4 = static_cast<int16_t>(std::max<int>(dinoVyQ4 + 54, 176));
        jumpHoldTicks = 0;
      }
    }
    return true;
  }
  return false;
}

bool Dino::OnTouchEvent(uint16_t /*x*/, uint16_t y) {
  if (mode == Mode::Playing && swipeDuckTicks > 0) {
    swipeDuckTicks = (y >= 120) ? 2 : 0;
  }
  return false;
}

void Dino::OnEvent(lv_obj_t* /*obj*/, lv_event_t event) {
  lv_point_t pt {};
  if (lv_indev_get_act() != nullptr) {
    lv_indev_get_point(lv_indev_get_act(), &pt);
  }

  if (mode == Mode::Ready) {
    if (event == LV_EVENT_RELEASED) {
      StartRun();
    }
    return;
  }

  if (mode == Mode::GameOver) {
    if (event == LV_EVENT_RELEASED && debounceTicks == 0) {
      StartRun();
    }
    return;
  }

  if (event == LV_EVENT_PRESSED || event == LV_EVENT_PRESSING) {
    const bool wantJump = (pt.y < 120);
    if (wantJump) {
      if (event == LV_EVENT_PRESSED && onGround) {
        jumpJustStarted = true;
      }
      jumpHeld = true;
      duckHeld = false;
    } else {
      duckHeld = true;
      jumpHeld = false;
    }
  } else if (event == LV_EVENT_RELEASED || event == LV_EVENT_PRESS_LOST) {
    jumpHeld = false;
    duckHeld = false;
  }
}

void Dino::DrawDino(const lv_area_t* clipArea) const {
  const int16_t dy = static_cast<int16_t>(dinoYQ4 >> 4);
  if (mode == Mode::GameOver) {
    DrawBitmap(kDinoX, dy, 12, kDinoDead, LV_COLOR_WHITE, clipArea);
    return;
  }
  const bool alt = ((animTicks & 2U) != 0U);
  if (isDucking) {
    DrawBitmap(kDinoX, dy, 18, alt ? kDinoDuckA : kDinoDuckB, LV_COLOR_WHITE, clipArea);
  } else {
    if (!onGround || mode == Mode::Ready) {
      DrawBitmap(kDinoX, dy, 12, kDinoStandA, LV_COLOR_WHITE, clipArea);
    } else {
      DrawBitmap(kDinoX, dy, 12, alt ? kDinoStandA : kDinoStandB, LV_COLOR_WHITE, clipArea);
    }
  }
}

void Dino::DrawObstacle(const Obstacle& o, const lv_area_t* clipArea) const {
  if (o.type == ObsType::None || o.x > 239 || o.x + o.w < 0) {
    return;
  }
  switch (o.type) {
    case ObsType::SmallCactus:
      DrawBitmap(o.x, o.y, 7, kCactusSmall, LV_COLOR_WHITE, clipArea);
      break;
    case ObsType::TallCactus:
      DrawBitmap(o.x, o.y, 8, kCactusTall, LV_COLOR_WHITE, clipArea);
      break;
    case ObsType::DoubleCactus:
      DrawBitmap(o.x, o.y, 7, kCactusSmall, LV_COLOR_WHITE, clipArea);
      DrawBitmap(static_cast<int16_t>(o.x + 14), o.y, 7, kCactusSmall, LV_COLOR_WHITE, clipArea);
      break;
    case ObsType::BirdLow:
    case ObsType::BirdHigh:
      DrawBitmap(o.x, o.y, 14, ((animTicks & 4U) != 0U) ? kBirdUp : kBirdDown, LV_COLOR_WHITE, clipArea);
      break;
    default:
      break;
  }
}

lv_design_res_t Dino::OnDesign(const lv_area_t* clipArea, lv_design_mode_t modeIn) {
  if (modeIn != LV_DESIGN_DRAW_MAIN) {
    return LV_DESIGN_RES_OK;
  }

  // Always pure dark black background, crisp monochrome foreground
  GameMenu::DrawFilledRect({0, 0, 239, 239}, clipArea, LV_COLOR_BLACK, 0);

  // Top score bar (classic Chrome HI + score)
  char buf[24];
  std::snprintf(buf, sizeof(buf), "HI %05lu  %05lu", static_cast<unsigned long>(highScore), static_cast<unsigned long>(score));
  const bool hideFlash = (flashTicks > 0 && (flashTicks & 2U) != 0U);
  GameMenu::DrawTextCenter({0, 6, 239, 24}, clipArea, &jetbrains_mono_14, hideFlash ? LV_COLOR_BLACK : LV_COLOR_WHITE, buf);

  // Drifting dim-gray clouds
  for (const auto& c : clouds) {
    GameMenu::DrawFilledRect({c.x, static_cast<lv_coord_t>(c.y + 4), static_cast<lv_coord_t>(c.x + 24), static_cast<lv_coord_t>(c.y + 7)},
                             clipArea,
                             kDim,
                             0);
    GameMenu::DrawFilledRect({static_cast<lv_coord_t>(c.x + 6), c.y, static_cast<lv_coord_t>(c.x + 18), static_cast<lv_coord_t>(c.y + 4)},
                             clipArea,
                             kDim,
                             0);
  }

  // Ground line & scrolling pebbles
  GameMenu::DrawFilledRect({0, kGroundY, 239, static_cast<lv_coord_t>(kGroundY + 1)}, clipArea, LV_COLOR_WHITE, 0);
  for (int16_t i = 0; i < 10; ++i) {
    int16_t px = static_cast<int16_t>((i * 29 + 240 - groundScroll) % 240);
    const int16_t py = static_cast<int16_t>(kGroundY + 4 + ((i & 1) * 3));
    const int16_t pw = (i % 3 == 0) ? 5 : 2;
    GameMenu::DrawFilledRect({px, py, static_cast<lv_coord_t>(px + pw), static_cast<lv_coord_t>(py + 1)}, clipArea, kGray, 0);
  }

  if (mode != Mode::Ready) {
    for (const auto& o : obstacles) {
      DrawObstacle(o, clipArea);
    }
  }
  DrawDino(clipArea);

  if (mode == Mode::Ready) {
    GameMenu::DrawTextCenter({0, 56, 239, 84}, clipArea, &jetbrains_mono_bold_20, LV_COLOR_WHITE, "DINO");
    GameMenu::DrawTextCenter({0, 92, 239, 110}, clipArea, &jetbrains_mono_14, kGray, "TOP: HOLD JUMP");
    GameMenu::DrawTextCenter({0, 186, 239, 206}, clipArea, &jetbrains_mono_14, kGray, "BOT: HOLD DUCK");
    GameMenu::DrawTextCenter({0, 210, 239, 228}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, "TAP TO START");
  } else if (mode == Mode::GameOver) {
    GameMenu::DrawTextCenter({0, 62, 239, 90}, clipArea, &jetbrains_mono_bold_20, LV_COLOR_WHITE, "GAME OVER");
    GameMenu::DrawFilledRect({62, 188, 178, 218}, clipArea, LV_COLOR_BLACK, 8, 1, LV_COLOR_WHITE);
    GameMenu::DrawTextCenter({62, 188, 178, 218}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, "TAP TO RETRY");
  }

  return LV_DESIGN_RES_OK;
}
