#include "displayapp/screens/WatchFaceLava.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <lvgl/lvgl.h>
#include "components/ble/NotificationManager.h"
#include "components/fs/FS.h"
#include "components/settings/Settings.h"

// Summary-only profiler (~180 B .bss, safe for FreeRTOS heap). Set to 1 to re-profile.
#define LAVA_PROFILE 0
#if LAVA_PROFILE && defined(NRF52)
#include <nrf.h>
#endif

using namespace Pinetime::Applications::Screens;

static_assert(sizeof(WatchFaceLava) <= 1800, "WatchFaceLava must stay lean on FreeRTOS heap");

namespace {
  struct PalRgb {
    uint8_t r, g, b;
  };

  constexpr uint16_t PackRgb565(uint8_t r, uint8_t g, uint8_t b) {
    const uint16_t c = static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
#if LV_COLOR_16_SWAP
    return static_cast<uint16_t>((c >> 8) | (c << 8));
#else
    return c;
#endif
  }

  // Seasonal & weather color families (3 shades each, tuned for #050508 OLED + white digits)
  constexpr PalRgb kPalFrost[3] = {{238, 245, 255}, {212, 230, 250}, {191, 216, 246}};
  constexpr PalRgb kPalIceBlue[3] = {{126, 224, 255}, {77, 210, 255}, {43, 184, 240}};
  constexpr PalRgb kPalRainBlue[3] = {{59, 130, 246}, {43, 104, 232}, {29, 78, 216}};
  constexpr PalRgb kPalWinterSteel[3] = {{92, 122, 234}, {78, 168, 222}, {63, 136, 197}};
  constexpr PalRgb kPalSpringGreen[3] = {{85, 235, 141}, {128, 240, 110}, {53, 223, 176}};
  constexpr PalRgb kPalSummerGreen[3] = {{22, 196, 112}, {28, 200, 154}, {15, 168, 120}};
  constexpr PalRgb kPalWarmRed[3] = {{255, 52, 92}, {255, 82, 68}, {232, 42, 91}};
  constexpr PalRgb kPalAutumnOrange[3] = {{255, 107, 26}, {255, 149, 26}, {232, 61, 47}};
  constexpr PalRgb kColorHeatAmber1 = {255, 170, 26};
  constexpr PalRgb kColorLightning = {255, 210, 14};

  constexpr uint16_t kColorBgRaw = PackRgb565(0x05, 0x05, 0x08);
  constexpr uint16_t kColorWhiteRaw = PackRgb565(0xF8, 0xF8, 0xFA);
  constexpr uint8_t kRedDigitR = 0xF8;
  constexpr uint8_t kRedDigitG = 0x1E;
  constexpr uint8_t kRedDigitB = 0x26;
  constexpr uint16_t kColorRedRaw = PackRgb565(kRedDigitR, kRedDigitG, kRedDigitB);

  __attribute__((always_inline)) inline lv_color_t RawToLvColor(uint16_t raw) {
    lv_color_t c;
    c.full = raw;
    return c;
  }

  // Zero-RAM integer coverage shade for pure digit (white) or single blob
  __attribute__((always_inline)) inline uint16_t ShadeSolidRaw(float d, uint8_t rCol, uint8_t gCol, uint8_t bCol, uint16_t solidRaw) {
    if (d >= 0.5f) {
      return kColorBgRaw;
    }
    if (d <= -0.5f) {
      return solidRaw;
    }
    int32_t cov = static_cast<int32_t>((0.5f - d) * 256.0f);
    if (cov < 0) {
      cov = 0;
    } else if (cov > 256) {
      cov = 256;
    }
    const uint8_t r8 = static_cast<uint8_t>(5 + (((static_cast<int32_t>(rCol) - 5) * cov) >> 8));
    const uint8_t g8 = static_cast<uint8_t>(5 + (((static_cast<int32_t>(gCol) - 5) * cov) >> 8));
    const uint8_t b8 = static_cast<uint8_t>(8 + (((static_cast<int32_t>(bCol) - 8) * cov) >> 8));
    return PackRgb565(r8, g8, b8);
  }

  __attribute__((always_inline)) inline uint16_t BlendPixelRaw(float d,
                                                               float bubMix,
                                                               uint8_t rCol,
                                                               uint8_t gCol,
                                                               uint8_t bCol,
                                                               uint8_t dR = 0xF8,
                                                               uint8_t dG = 0xF8,
                                                               uint8_t dB = 0xFA,
                                                               uint16_t dRaw = kColorWhiteRaw) {
    if (d >= 0.5f) {
      return kColorBgRaw;
    }
    if (d <= -0.5f && bubMix <= 0.08f) {
      return dRaw;
    }
    int32_t cov = (d <= -0.5f) ? 256 : static_cast<int32_t>((0.5f - d) * 256.0f);
    if (cov < 0) {
      cov = 0;
    } else if (cov > 256) {
      cov = 256;
    }
    if (bubMix <= 0.08f) {
      const uint8_t r8 = static_cast<uint8_t>(5 + (((static_cast<int32_t>(dR) - 5) * cov) >> 8));
      const uint8_t g8 = static_cast<uint8_t>(5 + (((static_cast<int32_t>(dG) - 5) * cov) >> 8));
      const uint8_t b8 = static_cast<uint8_t>(8 + (((static_cast<int32_t>(dB) - 8) * cov) >> 8));
      return PackRgb565(r8, g8, b8);
    }
    int32_t fgR = rCol;
    int32_t fgG = gCol;
    int32_t fgB = bCol;
    if (bubMix < 0.88f) {
      int32_t t = static_cast<int32_t>((bubMix - 0.08f) * 320.0f);
      if (t < 0) {
        t = 0;
      } else if (t > 256) {
        t = 256;
      }
      const int32_t mixT = (t * t * (768 - 2 * t)) >> 16;
      fgR = dR + (((static_cast<int32_t>(rCol) - dR) * mixT) >> 8);
      fgG = dG + (((static_cast<int32_t>(gCol) - dG) * mixT) >> 8);
      fgB = dB + (((static_cast<int32_t>(bCol) - dB) * mixT) >> 8);
    }
    const uint8_t r8 = static_cast<uint8_t>(5 + (((fgR - 5) * cov) >> 8));
    const uint8_t g8 = static_cast<uint8_t>(5 + (((fgG - 5) * cov) >> 8));
    const uint8_t b8 = static_cast<uint8_t>(8 + (((fgB - 8) * cov) >> 8));
    return PackRgb565(r8, g8, b8);
  }

  __attribute__((always_inline)) inline void FillTileSolid(lv_color_t* dispBuf,
                                                           const lv_area_t* dispArea,
                                                           int32_t dispW,
                                                           int32_t x0,
                                                           int32_t y0,
                                                           int32_t x1,
                                                           int32_t y1,
                                                           uint16_t raw) {
    const lv_color_t col = RawToLvColor(raw);
    for (int32_t y = y0; y <= y1; ++y) {
      lv_color_t* p = dispBuf + (y - dispArea->y1) * dispW + (x0 - dispArea->x1);
      for (int32_t x = x0; x <= x1; ++x) {
        *p++ = col;
      }
    }
  }

  constexpr float kDigitCenters[4][2] = {
    { 76.0f,  61.0f}, // H1 (top-left)
    {164.0f,  61.0f}, // H2 (top-right)
    { 76.0f, 179.0f}, // M1 (bottom-left)
    {164.0f, 179.0f}, // M2 (bottom-right)
  };

  constexpr float kGooK = 14.0f;
  constexpr float kBlobVisualPad = 9.0f; // actual visible smin reach near digits
  constexpr float kBlobCorePad = 5.0f;   // standalone blob pad in open space
  constexpr float kLobeK = 7.5f;
  constexpr float kBlobBlobK = 14.0f;
  constexpr float kStrokeR = 9.8f;
  constexpr TickType_t kMorphDurationTicks = pdMS_TO_TICKS(2000);
  constexpr uint32_t kTargetFrameMs = 33u; // steady 30 FPS cap

  // Bypass global -fno-builtin so Cortex-M4F emits 14-cycle vsqrt.f32 and 1-cycle vabs.f32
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
    {{{-24.0f, -18.0f,  24.0f, -18.0f,  23.0f, kStrokeR},
      { 24.0f, -18.0f,  24.0f,  18.0f,   0.0f, kStrokeR},
      { 24.0f,  18.0f, -24.0f,  18.0f,  23.0f, kStrokeR},
      {-24.0f,  18.0f, -24.0f, -18.0f,   0.0f, kStrokeR},
      {  0.0f,   0.0f,   0.0f,   0.0f,   0.0f, 8.6f}}},
    {{{-20.0f, -24.0f,   4.0f, -41.0f,   0.0f, kStrokeR},
      {  4.0f, -41.0f,   4.0f,  41.0f,   0.0f, kStrokeR},
      { 24.0f,  41.0f, -22.0f,  41.0f,   0.0f, kStrokeR},
      {  4.0f,  41.0f,   4.0f, -41.0f,   0.0f, 0.0f},
      {  4.0f,   0.0f,   4.0f,   0.0f,   0.0f, 0.0f}}},
    {{{-23.0f, -20.0f,  19.0f,  -6.0f,  27.5f, kStrokeR},
      { 19.0f,  -6.0f,   0.0f,  16.0f,   0.0f, 0.0f},
      { 24.0f,  41.0f, -24.0f,  41.0f,   0.0f, kStrokeR},
      {-24.0f,  41.0f,  19.0f,  -6.0f,  -2.0f, kStrokeR},
      {  0.0f,  41.0f,   0.0f,  41.0f,   0.0f, 0.0f}}},
    {{{-21.0f, -24.0f,   5.0f,  -4.0f,  28.0f, 9.5f},
      { -6.0f,  -4.0f,   7.0f,  -4.0f,   0.0f, 9.2f},
      {  7.0f,  -4.0f, -22.0f,  24.0f,  31.0f, 9.6f},
      {  7.0f,  -4.0f,  -6.0f,  -4.0f,   0.0f, 0.0f},
      {  0.0f,  -4.0f,   0.0f,  -4.0f,   0.0f, 0.0f}}},
    {{{  8.0f, -41.0f, -24.0f,  14.0f,   0.0f, kStrokeR},
      { 11.0f, -41.0f,  11.0f,  41.0f,   0.0f, kStrokeR},
      { 25.0f,  14.0f, -24.0f,  14.0f,   0.0f, kStrokeR},
      {-24.0f,  14.0f,   8.0f, -41.0f,   0.0f, 0.0f},
      { 11.0f,  14.0f,  11.0f,  14.0f,   0.0f, 0.0f}}},
    {{{-21.0f, -41.0f,  22.0f, -41.0f,   0.0f, kStrokeR},
      {-21.0f,  -8.0f,   3.0f,  -8.0f,   0.0f, kStrokeR},
      {  3.0f,  -8.0f, -22.0f,  24.0f,  32.0f, kStrokeR},
      {-21.0f,  -8.0f, -21.0f, -41.0f,   0.0f, kStrokeR},
      {  0.0f,  16.0f,   0.0f,  16.0f,   0.0f, 0.0f}}},
    {{{-24.0f, -12.0f,  10.0f, -41.0f,  10.0f, kStrokeR},
      {-24.0f,  17.0f,  24.0f,  17.0f,  24.0f, kStrokeR},
      { 24.0f,  17.0f, -24.0f,  17.0f,  24.0f, kStrokeR},
      {-24.0f,  17.0f, -24.0f, -12.0f,   0.0f, kStrokeR},
      {  0.0f,  17.0f,   0.0f,  17.0f,   0.0f, 0.0f}}},
    {{{-24.0f, -41.0f,  24.0f, -41.0f,   0.0f, kStrokeR},
      { 24.0f, -41.0f,  -6.0f,  41.0f,   2.5f, kStrokeR},
      { -6.0f,  41.0f,  24.0f, -41.0f,  -2.5f, 0.0f},
      {-24.0f, -41.0f,  24.0f, -41.0f,   0.0f, 0.0f},
      {  0.0f,   0.0f,   0.0f,   0.0f,   0.0f, 0.0f}}},
    {{{-21.0f, -22.0f,  21.0f, -22.0f,  19.5f, 9.3f},
      { 21.0f, -22.0f, -21.0f, -22.0f,  19.5f, 9.3f},
      { 24.0f,  19.0f, -24.0f,  19.0f,  22.0f, 9.6f},
      {-24.0f,  19.0f,  24.0f,  19.0f,  22.0f, 9.6f},
      {  0.0f,  -3.0f,   0.0f,  -3.0f,   0.0f, 0.0f}}},
    {{{-24.0f, -18.0f,  24.0f, -18.0f,  23.0f, kStrokeR},
      { 24.0f, -18.0f, -24.0f, -18.0f,  23.0f, kStrokeR},
      { 24.0f,  -2.0f,  -2.0f,  41.0f,   6.0f, kStrokeR},
      { 24.0f, -18.0f,  24.0f,  -2.0f,   0.0f, kStrokeR},
      {  0.0f, -18.0f,   0.0f, -18.0f,   0.0f, 0.0f}}},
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

#if LAVA_PROFILE
  inline void ProfInit() {
#if defined(NRF52)
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
#endif
  }

  inline uint32_t ProfCycles() {
#if defined(NRF52)
    return DWT->CYCCNT;
#else
    return 0u;
#endif
  }

  struct ProfBucket {
    uint32_t count;
    uint32_t sumDtUs;
    uint32_t maxDtUs;
    uint32_t sumStepUs;
    uint32_t sumDrawUs;
    uint32_t maxDrawUs;
    uint32_t sumDirtyPx;
    uint32_t sumStrips;
    uint32_t sumEvalDigit;
    uint32_t sumEvalLobe;
  };

  // Summary-only state (~180 B .bss, keeps FreeRTOS heap healthy!)
  struct ProfState {
    bool flushed;
    uint32_t flushedMorphCount;
    uint32_t lastRefreshCyc;
    uint32_t curStepUs;
    uint32_t curDrawCyc;
    uint32_t curStrips;
    uint32_t curDirtyPx;
    uint32_t curEvalDigit;
    uint32_t curEvalLobe;
    uint8_t curFlags;
    ProfBucket full;
    ProfBucket normal;
    ProfBucket morph;
  };

  ProfState g_prof {};

  void ProfReset() {
    std::memset(&g_prof, 0, sizeof(g_prof));
    ProfInit();
  }

  void ProfAdd(ProfBucket& b, uint32_t dtUs, uint32_t drawUs) {
    b.count++;
    b.sumDtUs += dtUs;
    if (dtUs > b.maxDtUs) {
      b.maxDtUs = dtUs;
    }
    b.sumStepUs += g_prof.curStepUs;
    b.sumDrawUs += drawUs;
    if (drawUs > b.maxDrawUs) {
      b.maxDrawUs = drawUs;
    }
    b.sumDirtyPx += g_prof.curDirtyPx;
    b.sumStrips += g_prof.curStrips;
    b.sumEvalDigit += g_prof.curEvalDigit;
    b.sumEvalLobe += g_prof.curEvalLobe;
  }

  void ProfWriteBucket(Pinetime::Controllers::FS& fs, lfs_file_t& f, const char* name, const ProfBucket& b) {
    char line[160];
    const int n = std::snprintf(line,
                                sizeof(line),
                                "SUM,%s,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu\n",
                                name,
                                static_cast<unsigned long>(b.count),
                                static_cast<unsigned long>(b.sumDtUs),
                                static_cast<unsigned long>(b.maxDtUs),
                                static_cast<unsigned long>(b.sumStepUs),
                                static_cast<unsigned long>(b.sumDrawUs),
                                static_cast<unsigned long>(b.maxDrawUs),
                                static_cast<unsigned long>(b.sumDirtyPx),
                                static_cast<unsigned long>(b.sumStrips),
                                static_cast<unsigned long>(b.sumEvalDigit),
                                static_cast<unsigned long>(b.sumEvalLobe));
    if (n > 0) {
      fs.FileWrite(&f, reinterpret_cast<const uint8_t*>(line), static_cast<uint32_t>(n));
    }
  }

  void ProfFlush(Pinetime::Controllers::FS& fs) {
    if ((g_prof.full.count + g_prof.normal.count + g_prof.morph.count) == 0u) {
      return;
    }
    lfs_file_t f;
    if (fs.FileOpen(&f, "/lava_prof.csv", LFS_O_RDWR | LFS_O_CREAT | LFS_O_TRUNC) != LFS_ERR_OK) {
      return;
    }
    static constexpr const char kHdr[] =
      "# pass2,bucket,n,sumDtUs,maxDtUs,sumStepUs,sumDrawUs,maxDrawUs,sumDirtyPx,sumStrips,sumEvalDigit,sumEvalLobe\n";
    fs.FileWrite(&f, reinterpret_cast<const uint8_t*>(kHdr), static_cast<uint32_t>(sizeof(kHdr) - 1));
    ProfWriteBucket(fs, f, "full", g_prof.full);
    ProfWriteBucket(fs, f, "normal", g_prof.normal);
    ProfWriteBucket(fs, f, "morph", g_prof.morph);
    fs.FileClose(&f);
    g_prof.flushed = true;
    g_prof.flushedMorphCount = g_prof.morph.count;
  }

  void ProfFinishFrame(uint32_t nowCyc, Pinetime::Controllers::FS& fs) {
    if (g_prof.curStrips == 0u || g_prof.lastRefreshCyc == 0u) {
      return;
    }
    const uint32_t dtUs = (nowCyc - g_prof.lastRefreshCyc) >> 6;
    const uint32_t drawUs = g_prof.curDrawCyc >> 6;
    ProfBucket& b = ((g_prof.curFlags & 1u) != 0u) ? g_prof.full : (((g_prof.curFlags & 2u) != 0u) ? g_prof.morph : g_prof.normal);
    ProfAdd(b, dtUs, drawUs);
    g_prof.curStrips = 0u;
    g_prof.curDrawCyc = 0u;
    g_prof.curDirtyPx = 0u;
    g_prof.curEvalDigit = 0u;
    g_prof.curEvalLobe = 0u;
    if (!g_prof.flushed && g_prof.normal.count >= 200u) {
      ProfFlush(fs);
    }
  }
#endif
}

__attribute__((optimize("Os"))) WatchFaceLava::WatchFaceLava(Controllers::DateTime& dateTimeController,
                             const Controllers::Battery& /*batteryController*/,
                             const Controllers::Ble& /*bleController*/,
                             const Controllers::AlarmController& /*alarmController*/,
                             Controllers::Timer& /*timerController*/,
                             Controllers::StopWatchController& /*stopWatchController*/,
                             Controllers::PomodoroController& /*pomodoroController*/,
                             Controllers::NotificationManager& notificationManager,
                             Controllers::Settings& settingsController,
                             Controllers::HeartRateController& /*heartRateController*/,
                             Controllers::MotionController& /*motionController*/,
                             Controllers::SimpleWeatherService& weatherService,
                             Controllers::FS& filesystem)
  : dateTimeController {dateTimeController},
    notificationManager {notificationManager},
    settingsController {settingsController},
    weatherService {weatherService},
    filesystem {filesystem} {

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

  UpdateBubblePalette(true);
  UpdateTimeDigits(false);
  InitBlobs();
  needFullInvalidate = false;
  lv_obj_invalidate(bgObject);
#if LAVA_PROFILE
  ProfReset();
#endif

  taskRefresh = lv_task_create(RefreshTaskCallback, kTargetFrameMs, LV_TASK_PRIO_MID, this);
}

WatchFaceLava::~WatchFaceLava() {
#if LAVA_PROFILE
  if (!g_prof.flushed || g_prof.morph.count > g_prof.flushedMorphCount) {
    ProfFlush(filesystem);
  }
#endif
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
#if LAVA_PROFILE
  if (!g_prof.flushed || g_prof.morph.count > g_prof.flushedMorphCount) {
    ProfFlush(filesystem);
  }
  g_prof.lastRefreshCyc = 0u;
  g_prof.curStrips = 0u;
  g_prof.curDrawCyc = 0u;
#endif
}

void WatchFaceLava::OnDisplayWake() {
  isSleeping = false;
  lastStepTick = xTaskGetTickCount();
  UpdateBubblePalette(true);
  UpdateTimeDigits(false);
#if LAVA_PROFILE
  g_prof.lastRefreshCyc = 0u;
#endif
}

__attribute__((optimize("Os"))) void WatchFaceLava::PrepareDigit(int qIdx, uint8_t dFrom, uint8_t dTo, float morphT) {
  const DigitDef& a = kDigitFont[dFrom % 10];
  const DigitDef& b = kDigitFont[dTo % 10];
  const float t = SmoothstepF(0.0f, 1.0f, morphT);
  PreparedDigit& pd = digits[qIdx];
  pd.cx = kDigitCenters[qIdx][0];
  pd.cy = kDigitCenters[qIdx][1];
  pd.count = 0;
  pd.segK = (morphT > 0.001f && morphT < 0.999f) ? (2.0f + 9.0f * sinf(3.14159265f * t)) : 0.0f;

  float minX = 1e6f;
  float maxX = -1e6f;
  float minY = 1e6f;
  float maxY = -1e6f;
  const float extraK = pd.segK * 0.25f + 2.0f;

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
    const float pad = r + extraK;

    minX = std::min(minX, std::min(x0, x1) - pad);
    maxX = std::max(maxX, std::max(x0, x1) + pad);
    minY = std::min(minY, std::min(y0, y1) - pad);
    maxY = std::max(maxY, std::max(y0, y1) + pad);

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
      ps.arc.endX = c;
      ps.arc.endY = arcR - s;

      // Sample 5 points along the arc so tight bbox handles shallow & >180-deg arcs accurately
      const float halfAng = acosf(ClampF(ps.arc.endY / arcR, -1.0f, 1.0f));
      for (int k = -1; k <= 1; ++k) {
        const float ang = halfAng * static_cast<float>(k) * 0.5f;
        const float ca = cosf(ang);
        const float sa = sinf(ang);
        const float px = ps.arc.cx + arcR * (ca * ux + sa * tx);
        const float py = ps.arc.cy + arcR * (ca * uy + sa * ty);
        minX = std::min(minX, px - pad);
        maxX = std::max(maxX, px + pad);
        minY = std::min(minY, py - pad);
        maxY = std::max(maxY, py + pad);
      }
      // Also catch exact cardinal extrema if arc spans > 90 deg
      const float apex = s;
      if (apex >= 0.5f * c) {
        const float ax = ps.arc.cx + arcR * ux;
        const float ay = ps.arc.cy + arcR * uy;
        minX = std::min(minX, ax - pad);
        maxX = std::max(maxX, ax + pad);
        minY = std::min(minY, ay - pad);
        maxY = std::max(maxY, ay + pad);
        // Check left/right/top/bottom extrema relative to center
        const float dirs[4][2] = {{1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f}};
        for (int di = 0; di < 4; ++di) {
          const float dotU = dirs[di][0] * ux + dirs[di][1] * uy;
          if (dotU * arcR >= ps.arc.endY) {
            const float ex = ps.arc.cx + arcR * dirs[di][0];
            const float ey = ps.arc.cy + arcR * dirs[di][1];
            minX = std::min(minX, ex - pad);
            maxX = std::max(maxX, ex + pad);
            minY = std::min(minY, ey - pad);
            maxY = std::max(maxY, ey + pad);
          }
        }
      }
    }
  }
  pd.minX = minX;
  pd.maxX = maxX;
  pd.minY = minY;
  pd.maxY = maxY;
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
        const float dArc2 = qx * qx + qy * qy;
        if (i > 0u) {
          const float maxAbs = best + k + s.r;
          if (maxAbs <= 0.0f) {
            continue;
          }
          const float lo = s.arc.arcR - maxAbs;
          const float hi = s.arc.arcR + maxAbs;
          if (dArc2 >= hi * hi || (lo > 0.0f && dArc2 <= lo * lo)) {
            continue;
          }
        }
        sd = FastAbs(FastSqrt(dArc2) - s.arc.arcR) - s.r;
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

__attribute__((noinline, optimize("Os"))) void WatchFaceLava::UpdateBubblePalette(bool force) {
  const uint8_t month = static_cast<uint8_t>(dateTimeController.Month());
  const uint8_t day = dateTimeController.Day();
  const uint8_t hour = dateTimeController.Hours();
  const uint32_t wVer = weatherService.GetHourlyVersion();
  if (!force && month == lastPaletteMonth && day == lastPaletteDay && hour == lastPaletteHour && wVer == lastWeatherVersion) {
    return;
  }
  lastPaletteMonth = static_cast<int8_t>(month);
  lastPaletteDay = static_cast<int8_t>(day);
  lastPaletteHour = static_cast<int8_t>(hour);
  lastWeatherVersion = wVer;

  // Meteorological seasons: Winter (Dec-Feb), Spring (Mar-May), Summer (Jun-Aug), Autumn (Sep-Nov)
  enum class Season : uint8_t { Winter, Spring, Summer, Autumn };
  Season season = Season::Winter;
  if (month >= 3 && month <= 5) {
    season = Season::Spring;
  } else if (month >= 6 && month <= 8) {
    season = Season::Summer;
  } else if (month >= 9 && month <= 11) {
    season = Season::Autumn;
  }

  bool hasWeather = false;
  int16_t tempC = 0;
  auto icon = Controllers::SimpleWeatherService::Icons::Unknown;

  if (auto cur = weatherService.Current(); cur.has_value()) {
    hasWeather = true;
    tempC = cur->temperature.Celsius();
    icon = cur->iconId;
  } else if (const auto* fc = weatherService.FindHourlyEntry(day, hour); fc != nullptr) {
    hasWeather = true;
    tempC = fc->tempC;
    icon = fc->iconId;
  }

  const PalRgb* seasonGreen = (season == Season::Spring) ? kPalSpringGreen : kPalSummerGreen;
  const PalRgb* famA = seasonGreen;
  const PalRgb* famB = seasonGreen;
  uint8_t countA = 6;
  bool isStorm = false;
  bool isHeatwave = false;
  bool isRain = false;

  if (!hasWeather) {
    switch (season) {
      case Season::Winter:
        famA = kPalWinterSteel;
        famB = kPalIceBlue;
        countA = 3;
        break;
      case Season::Spring:
      case Season::Summer:
        break;
      case Season::Autumn:
        famA = famB = kPalAutumnOrange;
        break;
    }
  } else {
    using Icons = Controllers::SimpleWeatherService::Icons;
    const bool isSnow = (icon == Icons::Snow);
    isStorm = (icon == Icons::Thunderstorm);
    isRain = (icon == Icons::CloudShowerHeavy || icon == Icons::CloudSunRain || isStorm);

    if (season == Season::Winter) {
      if (tempC < -3) {
        famA = isSnow ? kPalFrost : kPalIceBlue;
        famB = isRain ? kPalRainBlue : kPalIceBlue;
        countA = (isSnow || isRain) ? 3 : 6;
      } else if (isSnow) {
        famA = kPalFrost;
        famB = kPalIceBlue;
        countA = 4;
      } else {
        famA = famB = isRain ? kPalRainBlue : kPalWinterSteel;
      }
    } else if (season == Season::Autumn) {
      if (tempC < 10) {
        famA = isSnow ? kPalFrost : kPalIceBlue;
        famB = isSnow ? kPalIceBlue : (isRain ? kPalRainBlue : kPalAutumnOrange);
        countA = (isSnow || isRain) ? 3 : 4;
      } else {
        famA = isSnow ? kPalFrost : kPalAutumnOrange;
        famB = isRain ? kPalRainBlue : kPalAutumnOrange;
        countA = (isSnow || isRain) ? 3 : 6;
      }
    } else {
      // Spring & Summer
      if (tempC < 10) {
        famA = isSnow ? kPalFrost : kPalIceBlue;
        famB = isSnow ? kPalIceBlue : (isRain ? kPalRainBlue : seasonGreen);
        countA = (isSnow || isRain) ? 3 : 4;
      } else if (tempC < 20) {
        famA = isSnow ? kPalFrost : seasonGreen;
        famB = isRain ? kPalRainBlue : seasonGreen;
        countA = (isSnow || isRain) ? 3 : 6;
      } else {
        famA = isSnow ? kPalFrost : kPalWarmRed;
        famB = isSnow ? seasonGreen : (isRain ? kPalRainBlue : kPalWarmRed);
        countA = (isSnow || isRain) ? 3 : 6;
        isHeatwave = (!isSnow && tempC >= 28);
      }
    }
  }

  for (uint8_t i = 0; i < 6; ++i) {
    const PalRgb c = (i < countA) ? famA[i % 3] : famB[(i - countA) % 3];
    activePalette[i] = {c.r, c.g, c.b};
  }
  if (isHeatwave) {
    activePalette[4] = {kColorHeatAmber1.r, kColorHeatAmber1.g, kColorHeatAmber1.b};
    if (!isRain) {
      activePalette[5] = {kColorLightning.r, kColorLightning.g, kColorLightning.b};
    }
  }
  if (isStorm) {
    activePalette[5] = {kColorLightning.r, kColorLightning.g, kColorLightning.b};
  }
  for (uint8_t i = 0; i < 6; ++i) {
    activeSolid[i] = PackRgb565(activePalette[i].r, activePalette[i].g, activePalette[i].b);
  }
  if (!force) {
    needFullInvalidate = true;
  }
}

__attribute__((optimize("Os"))) void WatchFaceLava::SpawnBlob(LavaBlob& b, float startY) {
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

__attribute__((optimize("Os"))) void WatchFaceLava::InitBlobs() {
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
    const float lr = b.lobes[i].r;
    minX = std::min(minX, b.lobes[i].ox - lr);
    maxX = std::max(maxX, b.lobes[i].ox + lr);
    minY = std::min(minY, b.lobes[i].oy - lr);
    maxY = std::max(maxY, b.lobes[i].oy + lr);
  }
  bool nearDigit = false;
  for (int q = 0; q < 4; ++q) {
    const PreparedDigit& pd = digits[q];
    if (maxX + kBlobVisualPad >= pd.minX - 6.0f && minX - kBlobVisualPad <= pd.maxX + 6.0f &&
        maxY + kBlobVisualPad >= pd.minY - 6.0f && minY - kBlobVisualPad <= pd.maxY + 6.0f) {
      nearDigit = true;
      break;
    }
  }
  const float pad = nearDigit ? kBlobVisualPad : kBlobCorePad;
  b.minX = minX - pad;
  b.maxX = maxX + pad;
  b.minY = minY - pad;
  b.maxY = maxY + pad;
  b.currArea = MakeClampedArea(b.minX, b.minY, b.maxX, b.maxY);
}

void WatchFaceLava::StepAnimation(float dtSec) {
  animTimeSec += dtSec;
  if (animTimeSec > 3600.0f) {
    animTimeSec -= 3600.0f;
  }

  const TickType_t now = xTaskGetTickCount();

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

namespace {
  struct BlobSample {
    float d;
    uint8_t r, g, b;
  };
}

// Bilinear SDF renderer: soft blobs sampled on a 4x4 grid (~14x fewer lobe evals),
// crisp digits sampled on a 2x2 grid (~4x fewer digit evals), shaded per-pixel at 1x1 AA.
void WatchFaceLava::DrawFrame(lv_obj_t* obj, const lv_area_t* clipArea) {
  lv_disp_t* disp = _lv_refr_get_disp_refreshing();
  lv_disp_buf_t* vdb = lv_disp_get_buf(disp);
  const lv_area_t* dispArea = &vdb->area;
  auto* dispBuf = static_cast<lv_color_t*>(vdb->buf_act);

  lv_area_t drawArea;
  if (!_lv_area_intersect(&drawArea, clipArea, &obj->coords)) {
    return;
  }
#if LAVA_PROFILE
  const uint32_t profDrawStart = ProfCycles();
  uint32_t profEvalDigit = 0u;
  uint32_t profEvalLobe = 0u;
#endif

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

  const float digPad = (areaBlobMask != 0u) ? (kGooK + 4.0f) : 3.0f;
  uint8_t areaDigitMask = 0;
  for (int q = 0; q < 4; ++q) {
    const PreparedDigit& pd = digits[q];
    if (pd.maxX + digPad >= static_cast<float>(drawArea.x1) && pd.minX - digPad <= static_cast<float>(drawArea.x2) &&
        pd.maxY + digPad >= static_cast<float>(drawArea.y1) && pd.minY - digPad <= static_cast<float>(drawArea.y2)) {
      areaDigitMask |= static_cast<uint8_t>(1u << q);
    }
  }

  const int32_t dispW = lv_area_get_width(dispArea);
  if (areaBlobMask == 0u && areaDigitMask == 0u) {
    FillTileSolid(dispBuf, dispArea, dispW, drawArea.x1, drawArea.y1, drawArea.x2, drawArea.y2, kColorBgRaw);
#if LAVA_PROFILE
    g_prof.curDrawCyc += (ProfCycles() - profDrawStart);
    g_prof.curStrips++;
    g_prof.curDirtyPx += static_cast<uint32_t>(drawArea.x2 - drawArea.x1 + 1) * static_cast<uint32_t>(drawArea.y2 - drawArea.y1 + 1);
#endif
    return;
  }

  auto evalBlobs = [&](uint8_t mask, float fx, float fy) -> BlobSample {
    BlobSample out {32.0f, activePalette[0].r, activePalette[0].g, activePalette[0].b};
    bool first = true;
    for (int i = 0; i < MaxBlobs; ++i) {
      if ((mask & static_cast<uint8_t>(1u << i)) == 0u) {
        continue;
      }
      const LavaBlob& b = blobs[i];
      float db = 1e6f;
      for (uint8_t l = 0; l < b.lobeCount; ++l) {
#if LAVA_PROFILE
        profEvalLobe++;
#endif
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
      const RgbU8 pal = activePalette[b.colorIdx];
      if (first) {
        out = {db, pal.r, pal.g, pal.b};
        first = false;
      } else {
        float h = 0.0f;
        out.d = SminBlend(out.d, db, kBlobBlobK, h);
        const int32_t hq = static_cast<int32_t>(h * 256.0f);
        out.r = static_cast<uint8_t>(pal.r + (((static_cast<int32_t>(out.r) - pal.r) * hq) >> 8));
        out.g = static_cast<uint8_t>(pal.g + (((static_cast<int32_t>(out.g) - pal.g) * hq) >> 8));
        out.b = static_cast<uint8_t>(pal.b + (((static_cast<int32_t>(out.b) - pal.b) * hq) >> 8));
      }
    }
    return out;
  };

  auto evalDigits = [&](uint8_t mask, float fx, float fy) -> float {
    float d = 32.0f;
    for (int q = 0; q < 4; ++q) {
      if ((mask & static_cast<uint8_t>(1u << q)) == 0u) {
        continue;
      }
#if LAVA_PROFILE
      profEvalDigit++;
#endif
      const float sd = EvalDigitSdf(digits[q], fx, fy);
      if (sd < d) {
        d = sd;
      }
    }
    return d;
  };

  const int32_t tyStart = drawArea.y1 >> 2;
  const int32_t tyEnd = drawArea.y2 >> 2;
  const int32_t txAllStart = drawArea.x1 >> 2;
  const int32_t txAllEnd = drawArea.x2 >> 2;

  // Process in 32-px-wide (8-tile) horizontal chunks -> tiny ~160 B stack, full vertex reuse!
  for (int32_t txChunk0 = txAllStart; txChunk0 <= txAllEnd; txChunk0 += 8) {
    const int32_t txChunk1 = std::min<int32_t>(txChunk0 + 7, txAllEnd);
    const int32_t nTiles = txChunk1 - txChunk0 + 1;
    const float chunkX0 = static_cast<float>(txChunk0 << 2);
    const float chunkX1 = static_cast<float>((txChunk1 + 1) << 2);
    const float chunkY0 = static_cast<float>(tyStart << 2);
    const float chunkY1 = static_cast<float>((tyEnd + 1) << 2);

    uint8_t chunkBlobMask = 0u;
    int singleBlobIdx = -1;
    int blobCount = 0;
    for (int i = 0; i < MaxBlobs; ++i) {
      if ((areaBlobMask & static_cast<uint8_t>(1u << i)) == 0u) {
        continue;
      }
      const LavaBlob& b = blobs[i];
      if (b.maxX >= chunkX0 && b.minX <= chunkX1 && b.maxY >= chunkY0 && b.minY <= chunkY1) {
        chunkBlobMask |= static_cast<uint8_t>(1u << i);
        singleBlobIdx = i;
        blobCount++;
      }
    }
    if (blobCount != 1) {
      singleBlobIdx = -1;
    }

    const float cDigPad = (chunkBlobMask != 0u) ? (kGooK + 2.0f) : 2.0f;
    uint8_t chunkDigMask = 0u;
    for (int q = 0; q < 4; ++q) {
      if ((areaDigitMask & static_cast<uint8_t>(1u << q)) == 0u) {
        continue;
      }
      const PreparedDigit& pd = digits[q];
      if (pd.maxX + cDigPad >= chunkX0 && pd.minX - cDigPad <= chunkX1 &&
          pd.maxY + cDigPad >= chunkY0 && pd.minY - cDigPad <= chunkY1) {
        chunkDigMask |= static_cast<uint8_t>(1u << q);
      }
    }

    if (chunkBlobMask == 0u && chunkDigMask == 0u) {
      FillTileSolid(dispBuf,
                    dispArea,
                    dispW,
                    std::max<int32_t>(txChunk0 << 2, drawArea.x1),
                    drawArea.y1,
                    std::min<int32_t>(((txChunk1 + 1) << 2) - 1, drawArea.x2),
                    drawArea.y2,
                    kColorBgRaw);
      continue;
    }

    // Row buffers for 4x4 blob vertices (<= 9) and 2x2 digit vertices (<= 17)
    BlobSample blobTop[9];
    BlobSample blobBot[9];
    float digRowTop[17];
    float digRowMid[17];
    float digRowBot[17];

    auto sampleBlobRow = [&](BlobSample* dst, float fy) {
      for (int32_t i = 0; i <= nTiles; ++i) {
        dst[i] = evalBlobs(chunkBlobMask, chunkX0 + static_cast<float>(i << 2), fy);
      }
    };
    auto sampleDigRow = [&](float* dst, float fy) {
      const int32_t nVerts = nTiles * 2 + 1;
      for (int32_t i = 0; i < nVerts; ++i) {
        dst[i] = evalDigits(chunkDigMask, chunkX0 + static_cast<float>(i << 1), fy);
      }
    };

    if (chunkBlobMask != 0u) {
      sampleBlobRow(blobTop, chunkY0);
    }
    if (chunkDigMask != 0u) {
      sampleDigRow(digRowTop, chunkY0);
    }

    for (int32_t ty = tyStart; ty <= tyEnd; ++ty) {
      const int32_t yb = ty << 2;
      const int32_t y0 = std::max<int32_t>(yb, drawArea.y1);
      const int32_t y1 = std::min<int32_t>(yb + 3, drawArea.y2);

      if (chunkBlobMask != 0u) {
        sampleBlobRow(blobBot, static_cast<float>(yb + 4));
      }
      if (chunkDigMask != 0u) {
        sampleDigRow(digRowMid, static_cast<float>(yb + 2));
        sampleDigRow(digRowBot, static_cast<float>(yb + 4));
      }

      for (int32_t i = 0; i < nTiles; ++i) {
        const int32_t xb = (txChunk0 + i) << 2;
        const int32_t x0 = std::max<int32_t>(xb, drawArea.x1);
        const int32_t x1 = std::min<int32_t>(xb + 3, drawArea.x2);

        float bMin = 32.0f;
        float bMax = 32.0f;
        BlobSample bs00 {32.0f, 0, 0, 0};
        BlobSample bs10 = bs00;
        BlobSample bs01 = bs00;
        BlobSample bs11 = bs00;
        if (chunkBlobMask != 0u) {
          bs00 = blobTop[i];
          bs10 = blobTop[i + 1];
          bs01 = blobBot[i];
          bs11 = blobBot[i + 1];
          bMin = std::min(std::min(bs00.d, bs10.d), std::min(bs01.d, bs11.d));
          bMax = std::max(std::max(bs00.d, bs10.d), std::max(bs01.d, bs11.d));
        }

        const int32_t di = i * 2;
        float dMin = 32.0f;
        float dMax = 32.0f;
        if (chunkDigMask != 0u) {
          const float r0 = std::min(std::min(digRowTop[di], digRowTop[di + 1]), digRowTop[di + 2]);
          const float r1 = std::min(std::min(digRowMid[di], digRowMid[di + 1]), digRowMid[di + 2]);
          const float r2 = std::min(std::min(digRowBot[di], digRowBot[di + 1]), digRowBot[di + 2]);
          dMin = std::min(std::min(r0, r1), r2);
          const float m0 = std::max(std::max(digRowTop[di], digRowTop[di + 1]), digRowTop[di + 2]);
          const float m1 = std::max(std::max(digRowMid[di], digRowMid[di + 1]), digRowMid[di + 2]);
          const float m2 = std::max(std::max(digRowBot[di], digRowBot[di + 1]), digRowBot[di + 2]);
          dMax = std::max(std::max(m0, m1), m2);
        }

        const bool blobInactive = (chunkBlobMask == 0u) || (bMin >= kGooK + 1.0f) || (bMin - dMax >= kGooK + 1.0f);
        const bool digInactive = (chunkDigMask == 0u) || (dMin - bMax >= kGooK + 1.0f);
        const bool isM2Tile = hasUnreadNotif && ((chunkDigMask & 8u) != 0u) && (((chunkDigMask & 7u) == 0u) || (xb >= 120 && yb >= 120));
        const uint8_t digR = isM2Tile ? kRedDigitR : 0xF8;
        const uint8_t digG = isM2Tile ? kRedDigitG : 0xF8;
        const uint8_t digB = isM2Tile ? kRedDigitB : 0xFA;
        const uint16_t digRaw = isM2Tile ? kColorRedRaw : kColorWhiteRaw;

        // 1. Pure digit tile (2x2 bilinear SDF -> 1x1 AA)
        if (blobInactive) {
          if (dMin >= 0.75f) {
            FillTileSolid(dispBuf, dispArea, dispW, x0, y0, x1, y1, kColorBgRaw);
          } else if (dMax <= -0.75f) {
            FillTileSolid(dispBuf, dispArea, dispW, x0, y0, x1, y1, digRaw);
          } else {
            for (int32_t y = y0; y <= y1; ++y) {
              const int32_t sy = (y - yb) >> 1; // 0 or 1
              const float v = static_cast<float>((y - yb) & 1) * 0.5f;
              const float* dA = (sy == 0) ? digRowTop : digRowMid;
              const float* dB = (sy == 0) ? digRowMid : digRowBot;
              lv_color_t* p = dispBuf + (y - dispArea->y1) * dispW + (x0 - dispArea->x1);
              for (int32_t x = x0; x <= x1; ++x) {
                const int32_t sx = (x - xb) >> 1;
                const float u = static_cast<float>((x - xb) & 1) * 0.5f;
                const float d0 = dA[di + sx] + (dA[di + sx + 1] - dA[di + sx]) * u;
                const float d1 = dB[di + sx] + (dB[di + sx + 1] - dB[di + sx]) * u;
                *p++ = RawToLvColor(ShadeSolidRaw(d0 + (d1 - d0) * v, digR, digG, digB, digRaw));
              }
            }
          }
          continue;
        }

        // 2. Pure blob tile (4x4 bilinear SDF -> 1x1 AA)
        if (digInactive) {
          if (bMin >= 1.25f) {
            FillTileSolid(dispBuf, dispArea, dispW, x0, y0, x1, y1, kColorBgRaw);
          } else if (bMax <= -1.25f && singleBlobIdx >= 0) {
            FillTileSolid(dispBuf, dispArea, dispW, x0, y0, x1, y1, activeSolid[blobs[singleBlobIdx].colorIdx]);
          } else if (singleBlobIdx >= 0) {
            const uint8_t cIdx = blobs[singleBlobIdx].colorIdx;
            const RgbU8 pal = activePalette[cIdx];
            const uint16_t solid = activeSolid[cIdx];
            for (int32_t y = y0; y <= y1; ++y) {
              const float v = static_cast<float>(y - yb) * 0.25f;
              const float bl = bs00.d + (bs01.d - bs00.d) * v;
              const float br = bs10.d + (bs11.d - bs10.d) * v;
              const float stepX = (br - bl) * 0.25f;
              float db = bl + stepX * static_cast<float>(x0 - xb);
              lv_color_t* p = dispBuf + (y - dispArea->y1) * dispW + (x0 - dispArea->x1);
              for (int32_t x = x0; x <= x1; ++x) {
                *p++ = RawToLvColor(ShadeSolidRaw(db, pal.r, pal.g, pal.b, solid));
                db += stepX;
              }
            }
          } else {
            for (int32_t y = y0; y <= y1; ++y) {
              const float v = static_cast<float>(y - yb) * 0.25f;
              const float bl = bs00.d + (bs01.d - bs00.d) * v;
              const float br = bs10.d + (bs11.d - bs10.d) * v;
              const float rl = bs00.r + (bs01.r - bs00.r) * v;
              const float rr = bs10.r + (bs11.r - bs10.r) * v;
              const float gl = bs00.g + (bs01.g - bs00.g) * v;
              const float gr = bs10.g + (bs11.g - bs10.g) * v;
              const float cl = bs00.b + (bs01.b - bs00.b) * v;
              const float cr = bs10.b + (bs11.b - bs10.b) * v;
              lv_color_t* p = dispBuf + (y - dispArea->y1) * dispW + (x0 - dispArea->x1);
              for (int32_t x = x0; x <= x1; ++x) {
                const float u = static_cast<float>(x - xb) * 0.25f;
                const float db = bl + (br - bl) * u;
                const uint8_t cr8 = static_cast<uint8_t>(rl + (rr - rl) * u);
                const uint8_t cg8 = static_cast<uint8_t>(gl + (gr - gl) * u);
                const uint8_t cb8 = static_cast<uint8_t>(cl + (cr - cl) * u);
                *p++ = RawToLvColor(BlendPixelRaw(db, 1.0f, cr8, cg8, cb8));
              }
            }
          }
          continue;
        }

        // 3. Mixed blob + digit goo tile (fast reject then bilinear 1x1 blend)
        if (SminSimple(dMin, bMin, kGooK) >= 1.25f) {
          FillTileSolid(dispBuf, dispArea, dispW, x0, y0, x1, y1, kColorBgRaw);
          continue;
        }
        for (int32_t y = y0; y <= y1; ++y) {
          const float vb = static_cast<float>(y - yb) * 0.25f;
          const float bl = bs00.d + (bs01.d - bs00.d) * vb;
          const float br = bs10.d + (bs11.d - bs10.d) * vb;
          const float rl = bs00.r + (bs01.r - bs00.r) * vb;
          const float rr = bs10.r + (bs11.r - bs10.r) * vb;
          const float gl = bs00.g + (bs01.g - bs00.g) * vb;
          const float gr = bs10.g + (bs11.g - bs10.g) * vb;
          const float cl = bs00.b + (bs01.b - bs00.b) * vb;
          const float cr = bs10.b + (bs11.b - bs10.b) * vb;
          const int32_t sy = (y - yb) >> 1;
          const float vd = static_cast<float>((y - yb) & 1) * 0.5f;
          const float* dA = (sy == 0) ? digRowTop : digRowMid;
          const float* dB = (sy == 0) ? digRowMid : digRowBot;
          lv_color_t* p = dispBuf + (y - dispArea->y1) * dispW + (x0 - dispArea->x1);
          for (int32_t x = x0; x <= x1; ++x) {
            const float ub = static_cast<float>(x - xb) * 0.25f;
            const float dBub = bl + (br - bl) * ub;
            const int32_t sx = (x - xb) >> 1;
            const float ud = static_cast<float>((x - xb) & 1) * 0.5f;
            const float d0 = dA[di + sx] + (dA[di + sx + 1] - dA[di + sx]) * ud;
            const float d1 = dB[di + sx] + (dB[di + sx + 1] - dB[di + sx]) * ud;
            const float dDigit = d0 + (d1 - d0) * vd;
            float d = dDigit;
            float bubMix = 0.0f;
            if (dBub < kGooK) {
              float h = 1.0f;
              d = SminBlend(dDigit, dBub, kGooK, h);
              bubMix = 1.0f - h;
            }
            const uint8_t cr8 = static_cast<uint8_t>(rl + (rr - rl) * ub);
            const uint8_t cg8 = static_cast<uint8_t>(gl + (gr - gl) * ub);
            const uint8_t cb8 = static_cast<uint8_t>(cl + (cr - cl) * ub);
            *p++ = RawToLvColor(BlendPixelRaw(d, bubMix, cr8, cg8, cb8, digR, digG, digB, digRaw));
          }
        }
      }

      if (chunkBlobMask != 0u) {
        std::memcpy(blobTop, blobBot, static_cast<size_t>(nTiles + 1) * sizeof(BlobSample));
      }
      if (chunkDigMask != 0u) {
        std::memcpy(digRowTop, digRowBot, static_cast<size_t>(nTiles * 2 + 1) * sizeof(float));
      }
    }
  }

#if LAVA_PROFILE
  g_prof.curDrawCyc += (ProfCycles() - profDrawStart);
  g_prof.curStrips++;
  g_prof.curDirtyPx += static_cast<uint32_t>(drawArea.x2 - drawArea.x1 + 1) * static_cast<uint32_t>(drawArea.y2 - drawArea.y1 + 1);
  g_prof.curEvalDigit += profEvalDigit;
  g_prof.curEvalLobe += profEvalLobe;
#endif
}

__attribute__((optimize("Os"))) void WatchFaceLava::UpdateTimeDigits(bool animate) {
  currentDateTime = std::chrono::time_point_cast<std::chrono::minutes>(dateTimeController.CurrentDateTime());
  if (!currentDateTime.IsUpdated() && digitsInitialized) {
    return;
  }
  UpdateBubblePalette(false);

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
    lv_obj_invalidate(bgObject);
    needFullInvalidate = false;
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
#if LAVA_PROFILE
  const uint32_t profRefrStart = ProfCycles();
  if (!isSleeping) {
    ProfFinishFrame(profRefrStart, filesystem);
  }
#endif
  UpdateTimeDigits(!isSleeping);

  const bool unread = !notificationManager.IsEmpty();
  if (unread != hasUnreadNotif) {
    hasUnreadNotif = unread;
    if (!isSleeping) {
      const float cx = kDigitCenters[3][0];
      const float cy = kDigitCenters[3][1];
      const lv_area_t m2Area = MakeClampedArea(cx - 46.0f, cy - 62.0f, cx + 46.0f, cy + 62.0f);
      lv_obj_invalidate_area(bgObject, &m2Area);
    }
  }

  if (!isSleeping) {
    const TickType_t now = xTaskGetTickCount();
    const TickType_t deltaTicks = now - lastStepTick;
    lastStepTick = now;
    float dtSec = static_cast<float>(deltaTicks) / static_cast<float>(configTICK_RATE_HZ);
    if (dtSec > 0.1f) {
      dtSec = 0.1f;
    }
    if (dtSec > 0.0f || needFullInvalidate) {
#if LAVA_PROFILE
      const uint8_t wasFull = needFullInvalidate ? 1u : 0u;
      const uint32_t stepStart = ProfCycles();
#endif
      StepAnimation(dtSec);
#if LAVA_PROFILE
      g_prof.curStepUs = (ProfCycles() - stepStart) >> 6;
      g_prof.lastRefreshCyc = profRefrStart;
      uint8_t isMorph = 0u;
      for (int q = 0; q < 4; ++q) {
        if (morphActive[q]) {
          isMorph = 2u;
        }
      }
      g_prof.curFlags = static_cast<uint8_t>(wasFull | isMorph);
#endif
    }
  }
}
