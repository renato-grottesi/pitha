#include "displayapp/screens/WatchFaceLava.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <lvgl/lvgl.h>
#include "components/settings/Settings.h"

using namespace Pinetime::Applications::Screens;

static_assert(sizeof(WatchFaceLava) <= 1800, "WatchFaceLava must stay lean on FreeRTOS heap");

namespace {
  constexpr lv_color_t colorBg = LV_COLOR_MAKE(0x05, 0x05, 0x08);
  constexpr lv_color_t colorWhite = LV_COLOR_MAKE(0xF8, 0xF8, 0xFA);

  struct RgbF {
    float r, g, b;
  };

  // Vivid Polygons-inspired modernist lava blob palette
  constexpr RgbF kBlobPalette[6] = {
    {255.0f,  52.0f,  92.0f}, // Coral Red
    {  0.0f, 214.0f, 245.0f}, // Electric Cyan
    {255.0f, 210.0f,  14.0f}, // Vivid Yellow
    { 46.0f, 224.0f, 118.0f}, // Emerald Green
    {235.0f,  64.0f, 224.0f}, // Hot Magenta
    {255.0f, 132.0f,  30.0f}, // Tangerine Orange
  };

  constexpr float kDigitCenters[4][2] = {
    { 76.0f,  61.0f}, // H1 (top-left)
    {164.0f,  61.0f}, // H2 (top-right)
    { 76.0f, 179.0f}, // M1 (bottom-left)
    {164.0f, 179.0f}, // M2 (bottom-right)
  };

  constexpr float kDigitHalfW = 36.0f;
  constexpr float kDigitHalfH = 52.0f;
  constexpr float kGooK = 14.0f;
  constexpr float kBlobVisualPad = 9.0f; // actual visible smin reach outside lobe radius
  constexpr float kLobeK = 7.5f;
  constexpr float kBlobBlobK = 14.0f;
  constexpr float kStrokeR = 9.8f;
  constexpr TickType_t kMorphDurationTicks = pdMS_TO_TICKS(500);

  // Bypass global -fno-builtin so Cortex-M4F emits 14-cycle vsqrt.f32 and 1-cycle vabs.f32
  // instead of full libm function calls (bl sqrtf / bl fabsf) on every pixel!
  __attribute__((always_inline)) inline float FastSqrt(float x) {
#if defined(__ARM_FP) && (__ARM_FP & 4)
    float res;
    __asm__("vsqrt.f32 %0, %1" : "=t"(res) : "t"(x));
    return res;
#else
    return sqrtf(x);
#endif
  }

  __attribute__((always_inline)) inline float FastAbs(float x) {
#if defined(__ARM_FP) && (__ARM_FP & 4)
    float res;
    __asm__("vabs.f32 %0, %1" : "=t"(res) : "t"(x));
    return res;
#else
    return fabsf(x);
#endif
  }

  struct Stroke {
    float x0, y0, x1, y1, bulge, r;
  };

  struct DigitDef {
    Stroke s[5];
  };

  // Exact circular-arc + straight-capsule 5-primitive SDF font (0-9) matching
  // JetBrains Mono ExtraBold 145 proportions in WatchFacePolygons.
  constexpr DigitDef kDigitFont[10] = {
    // 0: smooth stadium pill + iconic JetBrains Mono center dot (5 prims)
    {{
      {-24.0f, -18.0f,  24.0f, -18.0f,  23.0f, kStrokeR},
      { 24.0f, -18.0f,  24.0f,  18.0f,   0.0f, kStrokeR},
      { 24.0f,  18.0f, -24.0f,  18.0f,  23.0f, kStrokeR},
      {-24.0f,  18.0f, -24.0f, -18.0f,   0.0f, kStrokeR},
      {  0.0f,   0.0f,   0.0f,   0.0f,   0.0f, 8.6f},
    }},
    // 1: angled top flag, thick vertical stem, crisp flat base (3 active prims)
    {{
      {-20.0f, -24.0f,   4.0f, -41.0f,   0.0f, kStrokeR},
      {  4.0f, -41.0f,   4.0f,  41.0f,   0.0f, kStrokeR},
      { 24.0f,  41.0f, -22.0f,  41.0f,   0.0f, kStrokeR},
      {  4.0f,  41.0f,   4.0f, -41.0f,   0.0f, 0.0f},
      {  4.0f,   0.0f,   4.0f,   0.0f,   0.0f, 0.0f},
    }},
    // 2: smooth circular top arch flowing tangentially into diagonal + flat base (3 active prims)
    {{
      {-23.0f, -20.0f,  19.0f,  -6.0f,  27.5f, kStrokeR},
      { 19.0f,  -6.0f,   0.0f,  16.0f,   0.0f, 0.0f},
      { 24.0f,  41.0f, -24.0f,  41.0f,   0.0f, kStrokeR},
      {-24.0f,  41.0f,  19.0f,  -6.0f,  -2.0f, kStrokeR},
      {  0.0f,  41.0f,   0.0f,  41.0f,   0.0f, 0.0f},
    }},
    // 3: two smooth circular bowls meeting at a crisp horizontal waist (3 active prims)
    {{
      {-21.0f, -24.0f,   5.0f,  -4.0f,  28.0f, 9.5f},
      { -6.0f,  -4.0f,   7.0f,  -4.0f,   0.0f, 9.2f},
      {  7.0f,  -4.0f, -22.0f,  24.0f,  31.0f, 9.6f},
      {  7.0f,  -4.0f,  -6.0f,  -4.0f,   0.0f, 0.0f},
      {  0.0f,  -4.0f,   0.0f,  -4.0f,   0.0f, 0.0f},
    }},
    // 4: bold clean diagonal, strong stem, wide crossbar (3 active prims)
    {{
      {  8.0f, -41.0f, -24.0f,  14.0f,   0.0f, kStrokeR},
      { 11.0f, -41.0f,  11.0f,  41.0f,   0.0f, kStrokeR},
      { 25.0f,  14.0f, -24.0f,  14.0f,   0.0f, kStrokeR},
      {-24.0f,  14.0f,   8.0f, -41.0f,   0.0f, 0.0f},
      { 11.0f,  14.0f,  11.0f,  14.0f,   0.0f, 0.0f},
    }},
    // 5: flat bold top flag, left drop, smooth circular lower bowl (4 active prims)
    {{
      {-21.0f, -41.0f,  22.0f, -41.0f,   0.0f, kStrokeR},
      {-21.0f,  -8.0f,   3.0f,  -8.0f,   0.0f, kStrokeR},
      {  3.0f,  -8.0f, -22.0f,  24.0f,  32.0f, kStrokeR},
      {-21.0f,  -8.0f, -21.0f, -41.0f,   0.0f, kStrokeR},
      {  0.0f,  16.0f,   0.0f,  16.0f,   0.0f, 0.0f},
    }},
    // 6: smooth top-left sweep + left stem + exact circular lower loop (4 active prims)
    {{
      {-24.0f, -12.0f,  10.0f, -41.0f,  10.0f, kStrokeR},
      {-24.0f,  17.0f,  24.0f,  17.0f,  24.0f, kStrokeR},
      { 24.0f,  17.0f, -24.0f,  17.0f,  24.0f, kStrokeR},
      {-24.0f,  17.0f, -24.0f, -12.0f,   0.0f, kStrokeR},
      {  0.0f,  17.0f,   0.0f,  17.0f,   0.0f, 0.0f},
    }},
    // 7: bold flat top bar + graceful sweeping diagonal (2 active prims!)
    {{
      {-24.0f, -41.0f,  24.0f, -41.0f,   0.0f, kStrokeR},
      { 24.0f, -41.0f,  -6.0f,  41.0f,   2.5f, kStrokeR},
      { -6.0f,  41.0f,  24.0f, -41.0f,  -2.5f, 0.0f},
      {-24.0f, -41.0f,  24.0f, -41.0f,   0.0f, 0.0f},
      {  0.0f,   0.0f,   0.0f,   0.0f,   0.0f, 0.0f},
    }},
    // 8: two smooth stacked circles (4 active prims)
    {{
      {-21.0f, -22.0f,  21.0f, -22.0f,  19.5f, 9.3f},
      { 21.0f, -22.0f, -21.0f, -22.0f,  19.5f, 9.3f},
      { 24.0f,  19.0f, -24.0f,  19.0f,  22.0f, 9.6f},
      {-24.0f,  19.0f,  24.0f,  19.0f,  22.0f, 9.6f},
      {  0.0f,  -3.0f,   0.0f,  -3.0f,   0.0f, 0.0f},
    }},
    // 9: slot-aligned with 8 (slots 0 & 1 = top circle) + sweeping diagonal tail (4 active prims)
    {{
      {-24.0f, -18.0f,  24.0f, -18.0f,  23.0f, kStrokeR},
      { 24.0f, -18.0f, -24.0f, -18.0f,  23.0f, kStrokeR},
      { 24.0f,  -2.0f,  -2.0f,  41.0f,   6.0f, kStrokeR},
      { 24.0f, -18.0f,  24.0f,  -2.0f,   0.0f, kStrokeR},
      {  0.0f, -18.0f,   0.0f, -18.0f,   0.0f, 0.0f},
    }},
  };

  inline float ClampF(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
  }

  inline float LerpF(float a, float b, float t) {
    return a + (b - a) * t;
  }

  inline float SmoothstepF(float e0, float e1, float x) {
    const float t = ClampF((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
  }

  __attribute__((always_inline)) inline float SminSimple(float a, float b, float k) {
    const float h = std::max(k - FastAbs(a - b), 0.0f);
    return std::min(a, b) - h * h * (0.25f / k);
  }

  __attribute__((always_inline)) inline float SminBlend(float a, float b, float k, float& hOut) {
    const float h = ClampF(0.5f + 0.5f * (b - a) * (1.0f / k), 0.0f, 1.0f);
    hOut = h;
    return LerpF(b, a, h) - k * h * (1.0f - h);
  }

  lv_area_t MakeClampedArea(float minX, float minY, float maxX, float maxY) {
    return lv_area_t {
      .x1 = static_cast<lv_coord_t>(std::clamp<int>(static_cast<int>(minX) - 1, 0, 239)),
      .y1 = static_cast<lv_coord_t>(std::clamp<int>(static_cast<int>(minY) - 1, 0, 239)),
      .x2 = static_cast<lv_coord_t>(std::clamp<int>(static_cast<int>(maxX) + 2, 0, 239)),
      .y2 = static_cast<lv_coord_t>(std::clamp<int>(static_cast<int>(maxY) + 2, 0, 239)),
    };
  }

  lv_design_res_t LavaDesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    if (mode == LV_DESIGN_COVER_CHK) {
      return LV_DESIGN_RES_COVER;
    }
    if (mode == LV_DESIGN_DRAW_MAIN) {
      auto* screen = static_cast<WatchFaceLava*>(obj->user_data);
      if (screen != nullptr) {
        screen->DrawFrame(obj, clipArea);
      }
    }
    return LV_DESIGN_RES_OK;
  }
}

WatchFaceLava::WatchFaceLava(Controllers::DateTime& dateTimeController,
                             const Controllers::Battery& /*batteryController*/,
                             const Controllers::Ble& /*bleController*/,
                             const Controllers::AlarmController& /*alarmController*/,
                             Controllers::Timer& /*timerController*/,
                             Controllers::StopWatchController& /*stopWatchController*/,
                             Controllers::PomodoroController& /*pomodoroController*/,
                             Controllers::NotificationManager& /*notificationManager*/,
                             Controllers::Settings& settingsController,
                             Controllers::HeartRateController& /*heartRateController*/,
                             Controllers::MotionController& /*motionController*/,
                             Controllers::SimpleWeatherService& /*weatherService*/)
  : dateTimeController {dateTimeController},
    settingsController {settingsController} {

  bgObject = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_size(bgObject, 240, 240);
  lv_obj_set_pos(bgObject, 0, 0);
  lv_obj_set_click(bgObject, false);
  bgObject->user_data = this;
  lv_obj_set_design_cb(bgObject, LavaDesignCallback);

  lastStepTick = xTaskGetTickCount();
  rngState ^= static_cast<uint32_t>(lastStepTick) * 2654435761u;
  if (rngState == 0u) {
    rngState = 0x51A7C0DEu;
  }

  UpdateTimeDigits(false);
  InitBlobs();
  needFullInvalidate = true;
  lv_obj_invalidate(bgObject);

  taskRefresh = lv_task_create(RefreshTaskCallback, LV_DISP_DEF_REFR_PERIOD, LV_TASK_PRIO_MID, this);
}

WatchFaceLava::~WatchFaceLava() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

uint32_t WatchFaceLava::NextRand() {
  uint32_t x = rngState;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rngState = x;
  return x;
}

float WatchFaceLava::RandRange(float lo, float hi) {
  const float u = static_cast<float>(NextRand() & 0xFFFFu) * (1.0f / 65535.0f);
  return lo + (hi - lo) * u;
}

void WatchFaceLava::OnDisplaySleep() {
  isSleeping = true;
}

void WatchFaceLava::OnDisplayWake() {
  isSleeping = false;
  lastStepTick = xTaskGetTickCount();
  UpdateTimeDigits(false);
  needFullInvalidate = true;
}

void WatchFaceLava::PrepareDigit(int qIdx, uint8_t dFrom, uint8_t dTo, float morphT) {
  const DigitDef& a = kDigitFont[dFrom % 10];
  const DigitDef& b = kDigitFont[dTo % 10];
  const float t = SmoothstepF(0.0f, 1.0f, morphT);
  PreparedDigit& pd = digits[qIdx];
  pd.cx = kDigitCenters[qIdx][0];
  pd.cy = kDigitCenters[qIdx][1];
  pd.count = 0;
  // segK == 0 for static digits enables exact min() without per-segment smin overhead!
  pd.segK = (morphT > 0.001f && morphT < 0.999f) ? (2.0f + 9.0f * sinf(3.14159265f * t)) : 0.0f;

  for (int i = 0; i < MaxPrims; ++i) {
    const float x0 = pd.cx + LerpF(a.s[i].x0, b.s[i].x0, t);
    const float y0 = pd.cy + LerpF(a.s[i].y0, b.s[i].y0, t);
    const float x1 = pd.cx + LerpF(a.s[i].x1, b.s[i].x1, t);
    const float y1 = pd.cy + LerpF(a.s[i].y1, b.s[i].y1, t);
    const float bulge = LerpF(a.s[i].bulge, b.s[i].bulge, t);
    const float r = LerpF(a.s[i].r, b.s[i].r, t);
    if (r < 0.2f) {
      continue;
    }

    PreStroke& ps = pd.prims[pd.count++];
    ps.r = r;
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float len2 = dx * dx + dy * dy;
    const float len = FastSqrt(len2);

    if (len < 1.0f || FastAbs(bulge) < 0.25f) {
      ps.isArc = false;
      ps.arcSign = 1;
      ps.line.x0 = x0;
      ps.line.y0 = y0;
      ps.line.dx = dx;
      ps.line.dy = dy;
      ps.line.invLen2 = (len2 > 1e-4f) ? (1.0f / len2) : 0.0f;
    } else {
      ps.isArc = true;
      const float invL = 1.0f / len;
      const float tx = dx * invL;
      const float ty = dy * invL;
      const float sign = (bulge >= 0.0f) ? 1.0f : -1.0f;
      ps.arcSign = (bulge >= 0.0f) ? 1 : -1;
      const float ux = sign * ty;
      const float uy = -sign * tx;
      const float s = FastAbs(bulge);
      const float c = 0.5f * len;
      const float arcR = (c * c + s * s) / (2.0f * s);
      ps.arc.cx = 0.5f * (x0 + x1) + (s - arcR) * ux;
      ps.arc.cy = 0.5f * (y0 + y1) + (s - arcR) * uy;
      ps.arc.arcR = arcR;
      ps.arc.tx = tx;
      ps.arc.ty = ty;
      ps.arc.endX = c;          // arcR * sinH == c
      ps.arc.endY = arcR - s;   // arcR * cosH == arcR - s
    }
  }
}

__attribute__((always_inline)) inline float WatchFaceLava::EvalDigitSdf(const PreparedDigit& d, float px, float py) const {
  float best = 1e6f;
  const float k = d.segK;
  for (uint8_t i = 0; i < d.count; ++i) {
    const PreStroke& s = d.prims[i];
    float sd;
    if (!s.isArc) {
      const float pax = px - s.line.x0;
      const float pay = py - s.line.y0;
      const float h = ClampF((pax * s.line.dx + pay * s.line.dy) * s.line.invLen2, 0.0f, 1.0f);
      const float ex = pax - s.line.dx * h;
      const float ey = pay - s.line.dy * h;
      const float d2 = ex * ex + ey * ey;
      if (i > 0u) {
        const float maxD = best + k + s.r;
        if (maxD <= 0.0f || d2 >= maxD * maxD) {
          continue;
        }
      }
      sd = FastSqrt(d2) - s.r;
    } else {
      const float rx = px - s.arc.cx;
      const float ry = py - s.arc.cy;
      const float qx = FastAbs(rx * s.arc.tx + ry * s.arc.ty);
      const float qy = static_cast<float>(s.arcSign) * (rx * s.arc.ty - ry * s.arc.tx);
      if (qx * s.arc.endY > qy * s.arc.endX) {
        const float ex = qx - s.arc.endX;
        const float ey = qy - s.arc.endY;
        const float d2 = ex * ex + ey * ey;
        if (i > 0u) {
          const float maxD = best + k + s.r;
          if (maxD <= 0.0f || d2 >= maxD * maxD) {
            continue;
          }
        }
        sd = FastSqrt(d2) - s.r;
      } else {
        sd = FastAbs(FastSqrt(qx * qx + qy * qy) - s.arc.arcR) - s.r;
      }
    }
    if (i == 0u) {
      best = sd;
    } else if (k > 0.0f) {
      best = SminSimple(best, sd, k);
    } else if (sd < best) {
      best = sd;
    }
  }
  return best;
}

void WatchFaceLava::SpawnBlob(LavaBlob& b, float startY) {
  b.active = true;
  b.hadPrevArea = false;
  b.baseR = RandRange(11.5f, 18.0f);
  b.baseX = RandRange(22.0f, 218.0f);
  b.x = b.baseX;
  b.y = startY;
  b.vy = RandRange(16.0f, 34.0f);
  b.swayAmp = RandRange(5.0f, 14.0f);
  b.swayFreq = RandRange(0.45f, 0.95f);
  b.phase = RandRange(0.0f, 6.283185f);
  b.wobbleSpeed = RandRange(1.4f, 2.5f);
  b.lobeCount = ((NextRand() & 1u) == 0u) ? 3u : 4u;
  uint8_t cIdx = static_cast<uint8_t>(NextRand() % 6u);
  if (cIdx == lastColorIdx) {
    cIdx = static_cast<uint8_t>((cIdx + 1u + (NextRand() % 4u)) % 6u);
  }
  lastColorIdx = cIdx;
  b.colorIdx = cIdx;
  b.cooldownSec = 0.0f;
  UpdateBlobLobes(b);
  b.prevArea = b.currArea;
}

void WatchFaceLava::InitBlobs() {
  const float initYs[3] = {84.0f, 148.0f, 214.0f};
  for (int i = 0; i < MaxBlobs; ++i) {
    blobs[i] = LavaBlob {};
    if (i < 3) {
      SpawnBlob(blobs[i], initYs[i]);
    } else {
      blobs[i].active = false;
      blobs[i].hadPrevArea = false;
      blobs[i].cooldownSec = RandRange(0.6f, 2.2f);
    }
  }
}

void WatchFaceLava::UpdateBlobLobes(LavaBlob& b) {
  const float p = b.phase + animTimeSec * b.wobbleSpeed;
  const float r = b.baseR;

  b.lobes[0] = {b.x + sinf(p * 1.1f) * r * 0.22f,
                b.y + cosf(p * 0.8f) * r * 0.20f,
                r * 0.72f};
  b.lobes[1] = {b.x + cosf(p * 0.95f + 0.9f) * r * 0.78f,
                b.y - r * 0.52f + sinf(p * 1.35f) * r * 0.28f,
                r * (0.56f + 0.10f * sinf(p * 1.5f))};
  b.lobes[2] = {b.x - cosf(p * 0.75f + 0.4f) * r * 0.68f,
                b.y + r * 0.68f + cosf(p * 1.15f + 1.8f) * r * 0.26f,
                r * (0.50f + 0.11f * cosf(p * 1.25f))};
  if (b.lobeCount >= 4u) {
    b.lobes[3] = {b.x + sinf(p * 1.45f + 2.5f) * r * 0.86f,
                  b.y + sinf(p * 0.65f + 1.1f) * r * 0.56f,
                  r * (0.44f + 0.09f * sinf(p * 1.85f + 1.0f))};
  }

  float minX = 1e9f;
  float maxX = -1e9f;
  float minY = 1e9f;
  float maxY = -1e9f;
  for (uint8_t i = 0; i < b.lobeCount; ++i) {
    const float pad = b.lobes[i].r + kBlobVisualPad;
    minX = std::min(minX, b.lobes[i].ox - pad);
    maxX = std::max(maxX, b.lobes[i].ox + pad);
    minY = std::min(minY, b.lobes[i].oy - pad);
    maxY = std::max(maxY, b.lobes[i].oy + pad);
  }
  b.minX = minX;
  b.maxX = maxX;
  b.minY = minY;
  b.maxY = maxY;
  b.currArea = MakeClampedArea(minX, minY, maxX, maxY);
}

void WatchFaceLava::StepAnimation(float dtSec) {
  animTimeSec += dtSec;
  if (animTimeSec > 3600.0f) {
    animTimeSec -= 3600.0f;
  }

  const TickType_t now = xTaskGetTickCount();

  // 1. Advance any active 0.5s digit morphs
  for (int q = 0; q < 4; ++q) {
    if (!morphActive[q]) {
      continue;
    }
    const TickType_t elapsed = now - morphStartTick[q];
    float t = static_cast<float>(elapsed) / static_cast<float>(kMorphDurationTicks);
    if (t >= 1.0f) {
      t = 1.0f;
      fromDigit[q] = toDigit[q];
      morphActive[q] = false;
    }
    PrepareDigit(q, fromDigit[q], toDigit[q], t);
    if (!needFullInvalidate) {
      const float cx = kDigitCenters[q][0];
      const float cy = kDigitCenters[q][1];
      const lv_area_t digArea = MakeClampedArea(cx - 42.0f, cy - 58.0f, cx + 42.0f, cy + 58.0f);
      lv_obj_invalidate_area(bgObject, &digArea);
    }
  }

  // 2. Step rising bubbly lava blobs and invalidate only their dirty unions
  for (int i = 0; i < MaxBlobs; ++i) {
    LavaBlob& b = blobs[i];
    if (!b.active) {
      b.cooldownSec -= dtSec;
      if (b.cooldownSec <= 0.0f) {
        SpawnBlob(b, 240.0f + 26.0f);
      }
      continue;
    }

    b.prevArea = b.currArea;
    b.hadPrevArea = true;

    b.y -= b.vy * dtSec;
    b.x = ClampF(b.baseX + sinf(animTimeSec * b.swayFreq + b.phase) * b.swayAmp, 14.0f, 226.0f);
    UpdateBlobLobes(b);

    if (b.maxY < -2.0f) {
      b.active = false;
      b.cooldownSec = RandRange(0.5f, 3.2f);
      if (!needFullInvalidate && b.hadPrevArea) {
        lv_obj_invalidate_area(bgObject, &b.prevArea);
      }
      b.hadPrevArea = false;
      continue;
    }

    if (!needFullInvalidate && !(b.minY > 239.0f && b.prevArea.y1 >= 239)) {
      lv_area_t dirty;
      _lv_area_join(&dirty, &b.prevArea, &b.currArea);
      lv_obj_invalidate_area(bgObject, &dirty);
    }
  }

  if (needFullInvalidate) {
    lv_obj_invalidate(bgObject);
    needFullInvalidate = false;
  }
}

void WatchFaceLava::DrawFrame(lv_obj_t* obj, const lv_area_t* clipArea) {
  lv_disp_t* disp = _lv_refr_get_disp_refreshing();
  lv_disp_buf_t* vdb = lv_disp_get_buf(disp);
  const lv_area_t* dispArea = &vdb->area;
  auto* dispBuf = static_cast<lv_color_t*>(vdb->buf_act);

  lv_area_t drawArea;
  if (!_lv_area_intersect(&drawArea, clipArea, &obj->coords)) {
    return;
  }

  uint8_t areaBlobMask = 0;
  for (int i = 0; i < MaxBlobs; ++i) {
    const LavaBlob& b = blobs[i];
    if (!b.active) {
      continue;
    }
    if (b.maxX >= static_cast<float>(drawArea.x1) && b.minX <= static_cast<float>(drawArea.x2) &&
        b.maxY >= static_cast<float>(drawArea.y1) && b.minY <= static_cast<float>(drawArea.y2)) {
      areaBlobMask |= static_cast<uint8_t>(1u << i);
    }
  }

  // Pad digit AABB by kGooK only when blobs exist in this area (otherwise 2px is exact!)
  const float digPad = (areaBlobMask != 0u) ? (kGooK + 2.0f) : 2.0f;
  uint8_t areaDigitMask = 0;
  for (int q = 0; q < 4; ++q) {
    const float cx = digits[q].cx;
    const float cy = digits[q].cy;
    if (cx + kDigitHalfW + digPad >= static_cast<float>(drawArea.x1) &&
        cx - kDigitHalfW - digPad <= static_cast<float>(drawArea.x2) &&
        cy + kDigitHalfH + digPad >= static_cast<float>(drawArea.y1) &&
        cy - kDigitHalfH - digPad <= static_cast<float>(drawArea.y2)) {
      areaDigitMask |= static_cast<uint8_t>(1u << q);
    }
  }

  const int32_t dispW = lv_area_get_width(dispArea);
  const int32_t xStart = drawArea.x1;
  const int32_t xEnd = drawArea.x2;

  for (int32_t y = drawArea.y1; y <= drawArea.y2; ++y) {
    lv_color_t* row = dispBuf + (y - dispArea->y1) * dispW + (xStart - dispArea->x1);
    const float fy = static_cast<float>(y);

    uint8_t rowBlobMask = 0;
    if (areaBlobMask != 0u) {
      for (int i = 0; i < MaxBlobs; ++i) {
        if ((areaBlobMask & static_cast<uint8_t>(1u << i)) == 0u) {
          continue;
        }
        if (fy >= blobs[i].minY && fy <= blobs[i].maxY) {
          rowBlobMask |= static_cast<uint8_t>(1u << i);
        }
      }
    }

    const float rowPad = (rowBlobMask != 0u) ? (kBlobVisualPad + 2.0f) : 2.0f;
    uint8_t rowDigitMask = 0;
    if (areaDigitMask != 0u) {
      for (int q = 0; q < 4; ++q) {
        if ((areaDigitMask & static_cast<uint8_t>(1u << q)) == 0u) {
          continue;
        }
        if (FastAbs(fy - digits[q].cy) <= kDigitHalfH + rowPad) {
          rowDigitMask |= static_cast<uint8_t>(1u << q);
        }
      }
    }

    // Ultra-fast empty scanline: fill solid background
    if (rowBlobMask == 0u && rowDigitMask == 0u) {
      for (int32_t x = xStart; x <= xEnd; ++x) {
        *row++ = colorBg;
      }
      continue;
    }

    // Fast scanline with digits only (no blobs)
    if (rowBlobMask == 0u) {
      for (int32_t x = xStart; x <= xEnd; ++x) {
        const float fx = static_cast<float>(x);
        float d = 32.0f;
        for (int q = 0; q < 4; ++q) {
          if ((rowDigitMask & static_cast<uint8_t>(1u << q)) == 0u) {
            continue;
          }
          if (FastAbs(fx - digits[q].cx) > kDigitHalfW + 2.0f) {
            continue;
          }
          const float sd = EvalDigitSdf(digits[q], fx, fy);
          if (sd < d) {
            d = sd;
          }
        }
        if (d >= 0.5f) {
          *row++ = colorBg;
        } else if (d <= -0.5f) {
          *row++ = colorWhite;
        } else {
          const float cov = 0.5f - d;
          const uint8_t r8 = static_cast<uint8_t>(5.0f + 243.0f * cov);
          const uint8_t g8 = static_cast<uint8_t>(5.0f + 243.0f * cov);
          const uint8_t b8 = static_cast<uint8_t>(8.0f + 242.0f * cov);
          *row++ = LV_COLOR_MAKE(r8, g8, b8);
        }
      }
      continue;
    }

    // Scanline with active bubbly lava blob(s)
    for (int32_t x = xStart; x <= xEnd; ++x) {
      const float fx = static_cast<float>(x);

      float dBub = 1e6f;
      RgbF bCol = kBlobPalette[0];
      for (int i = 0; i < MaxBlobs; ++i) {
        if ((rowBlobMask & static_cast<uint8_t>(1u << i)) == 0u) {
          continue;
        }
        const LavaBlob& b = blobs[i];
        if (fx < b.minX || fx > b.maxX) {
          continue;
        }
        float db = 1e6f;
        for (uint8_t l = 0; l < b.lobeCount; ++l) {
          const float dx = fx - b.lobes[l].ox;
          const float dy = fy - b.lobes[l].oy;
          const float d2 = dx * dx + dy * dy;
          if (l > 0u) {
            const float maxD = db + kLobeK + b.lobes[l].r;
            if (maxD <= 0.0f || d2 >= maxD * maxD) {
              continue;
            }
          }
          const float dl = FastSqrt(d2) - b.lobes[l].r;
          db = (l == 0u) ? dl : SminSimple(db, dl, kLobeK);
        }
        const RgbF& pal = kBlobPalette[b.colorIdx];
        if (dBub > 1e5f) {
          dBub = db;
          bCol = pal;
        } else {
          float h = 0.0f;
          dBub = SminBlend(dBub, db, kBlobBlobK, h);
          bCol.r = LerpF(pal.r, bCol.r, h);
          bCol.g = LerpF(pal.g, bCol.g, h);
          bCol.b = LerpF(pal.b, bCol.b, h);
        }
      }

      float dDigit = 32.0f;
      if (rowDigitMask != 0u) {
        const float xPad = (dBub < kGooK) ? (kBlobVisualPad + 2.0f) : 2.0f;
        for (int q = 0; q < 4; ++q) {
          if ((rowDigitMask & static_cast<uint8_t>(1u << q)) == 0u) {
            continue;
          }
          if (FastAbs(fx - digits[q].cx) > kDigitHalfW + xPad) {
            continue;
          }
          const float sd = EvalDigitSdf(digits[q], fx, fy);
          if (sd < dDigit) {
            dDigit = sd;
          }
        }
      }

      float d = dDigit;
      float bubMix = 0.0f;
      if (dBub < kGooK) {
        float h = 1.0f;
        d = SminBlend(dDigit, dBub, kGooK, h);
        bubMix = 1.0f - h;
      }

      if (d >= 0.5f) {
        *row++ = colorBg;
      } else if (d <= -0.5f && bubMix <= 0.08f) {
        *row++ = colorWhite;
      } else {
        const float cov = ClampF(0.5f - d, 0.0f, 1.0f);
        const float mixT = SmoothstepF(0.08f, 0.88f, bubMix);
        const float fgR = LerpF(248.0f, bCol.r, mixT);
        const float fgG = LerpF(248.0f, bCol.g, mixT);
        const float fgB = LerpF(250.0f, bCol.b, mixT);
        const uint8_t r8 = static_cast<uint8_t>(LerpF(5.0f, fgR, cov));
        const uint8_t g8 = static_cast<uint8_t>(LerpF(5.0f, fgG, cov));
        const uint8_t b8 = static_cast<uint8_t>(LerpF(8.0f, fgB, cov));
        *row++ = LV_COLOR_MAKE(r8, g8, b8);
      }
    }
  }
}

void WatchFaceLava::UpdateTimeDigits(bool animate) {
  currentDateTime = std::chrono::time_point_cast<std::chrono::minutes>(dateTimeController.CurrentDateTime());
  if (!currentDateTime.IsUpdated() && digitsInitialized) {
    return;
  }

  uint8_t hour = dateTimeController.Hours();
  const uint8_t minute = dateTimeController.Minutes();
  if (settingsController.GetClockType() == Controllers::Settings::ClockType::H12) {
    if (hour == 0) {
      hour = 12;
    } else if (hour > 12) {
      hour = static_cast<uint8_t>(hour - 12);
    }
  }

  const uint8_t target[4] = {
    static_cast<uint8_t>(hour / 10),
    static_cast<uint8_t>(hour % 10),
    static_cast<uint8_t>(minute / 10),
    static_cast<uint8_t>(minute % 10),
  };

  if (!digitsInitialized || !animate) {
    for (int q = 0; q < 4; ++q) {
      fromDigit[q] = target[q];
      toDigit[q] = target[q];
      morphActive[q] = false;
      PrepareDigit(q, target[q], target[q], 0.0f);
    }
    digitsInitialized = true;
    needFullInvalidate = true;
    return;
  }

  const TickType_t now = xTaskGetTickCount();
  for (int q = 0; q < 4; ++q) {
    if (toDigit[q] != target[q]) {
      fromDigit[q] = toDigit[q];
      toDigit[q] = target[q];
      morphActive[q] = true;
      morphStartTick[q] = now;
    }
  }
}

void WatchFaceLava::Refresh() {
  UpdateTimeDigits(!isSleeping);

  if (!isSleeping) {
    const TickType_t now = xTaskGetTickCount();
    const TickType_t deltaTicks = now - lastStepTick;
    lastStepTick = now;
    float dtSec = static_cast<float>(deltaTicks) / static_cast<float>(configTICK_RATE_HZ);
    if (dtSec > 0.1f) {
      dtSec = 0.1f;
    }
    if (dtSec > 0.0f || needFullInvalidate) {
      StepAnimation(dtSec);
    }
  }
}
