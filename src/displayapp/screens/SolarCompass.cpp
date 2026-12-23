#include "displayapp/screens/SolarCompass.h"
#include "components/ble/HomeAssistantService.h"
#include "components/ble/SimpleWeatherService.h"
#include "components/datetime/DateTimeController.h"
#include "components/fs/FS.h"
#include "components/motion/MotionController.h"
#include "components/motor/MotorController.h"
#include "displayapp/screens/GameMenu.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>

using namespace Pinetime::Applications::Screens;

static_assert(sizeof(SolarCompass) <= 256, "SolarCompass must stay lean on FreeRTOS heap");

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

  constexpr const char* kCompassPath = "/compass.dat";
  constexpr uint32_t kCompassMagic = 0x434F4D50u; // "COMP"
  constexpr uint16_t kCompassVersion = 1;

  constexpr float kPi = 3.14159265358979323846f;
  constexpr float kDegToRad = kPi / 180.0f;
  constexpr float kRadToDeg = 180.0f / kPi;

  constexpr lv_color_t kColorIndigo = LV_COLOR_MAKE(0x7B, 0x8F, 0xFF);
  constexpr lv_color_t kColorIndigoBg = LV_COLOR_MAKE(0x18, 0x1D, 0x38);
  constexpr lv_color_t kColorRed = LV_COLOR_MAKE(0xE7, 0x4C, 0x3C);

  constexpr lv_coord_t kCx = 120;
  constexpr lv_coord_t kCy = 118;
  constexpr lv_coord_t kOuterR = 74;
  constexpr lv_coord_t kTickR = 70;
  constexpr lv_coord_t kLabelR = 54;
  constexpr int32_t kMaxBubblePx = 11;

  // Hitboxes
  constexpr lv_area_t kAreaTimePill = {8, 6, 94, 28};
  constexpr lv_area_t kAreaLatPill = {142, 6, 232, 28};
  constexpr lv_area_t kAreaLatM5 = {18, 68, 56, 106};
  constexpr lv_area_t kAreaLatM1 = {62, 68, 92, 106};
  constexpr lv_area_t kAreaLatVal = {92, 68, 148, 106};
  constexpr lv_area_t kAreaLatP1 = {148, 68, 178, 106};
  constexpr lv_area_t kAreaLatP5 = {184, 68, 222, 106};
  constexpr lv_area_t kAreaOffM60 = {20, 150, 82, 180};
  constexpr lv_area_t kAreaOff0 = {89, 150, 151, 180};
  constexpr lv_area_t kAreaOffP60 = {158, 150, 220, 180};
  constexpr lv_area_t kAreaBack = {12, 198, 228, 230};

  struct PersistedCompass {
    uint32_t magic = 0;
    uint16_t version = 0;
    int16_t latX10 = 460;
    int16_t solarOffsetMin = 0;
    uint16_t flags = 0; // bit0 = haSynced
    uint32_t checksum = 0;
  };
  static_assert(sizeof(PersistedCompass) == 16, "PersistedCompass must stay 16 bytes");

  uint32_t sLastFlushedHaVersion = 0;

  uint32_t FnvChecksum(const void* data, size_t len) {
    uint32_t h = 2166136261u;
    const auto* b = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
      h ^= b[i];
      h *= 16777619u;
    }
    return h;
  }

  bool ReadFileConfig(Pinetime::Controllers::FS& fs, PersistedCompass& out) {
    lfs_file_t f;
    if (fs.FileOpen(&f, kCompassPath, LFS_O_RDONLY) != LFS_ERR_OK) {
      return false;
    }
    PersistedCompass tmp {};
    const int n = fs.FileRead(&f, reinterpret_cast<uint8_t*>(&tmp), sizeof(tmp));
    fs.FileClose(&f);
    if (n != static_cast<int>(sizeof(tmp)) || tmp.magic != kCompassMagic || tmp.version != kCompassVersion) {
      return false;
    }
    if (tmp.checksum != FnvChecksum(&tmp, offsetof(PersistedCompass, checksum))) {
      return false;
    }
    tmp.latX10 = std::clamp<int16_t>(tmp.latX10, -800, 800);
    tmp.solarOffsetMin = std::clamp<int16_t>(tmp.solarOffsetMin, -720, 720);
    out = tmp;
    return true;
  }

  void WriteFileConfig(Pinetime::Controllers::FS& fs, int16_t latX10, int16_t offsetMin, bool haSynced) {
    PersistedCompass existing {};
    const uint16_t flags = haSynced ? 1U : 0U;
    if (ReadFileConfig(fs, existing) && existing.latX10 == latX10 && existing.solarOffsetMin == offsetMin && existing.flags == flags) {
      return; // Avoid redundant NOR writes
    }
    PersistedCompass rec {};
    rec.magic = kCompassMagic;
    rec.version = kCompassVersion;
    rec.latX10 = latX10;
    rec.solarOffsetMin = offsetMin;
    rec.flags = flags;
    rec.checksum = FnvChecksum(&rec, offsetof(PersistedCompass, checksum));
    lfs_file_t f;
    if (fs.FileOpen(&f, kCompassPath, LFS_O_RDWR | LFS_O_CREAT | LFS_O_TRUNC) != LFS_ERR_OK) {
      return;
    }
    fs.FileWrite(&f, reinterpret_cast<const uint8_t*>(&rec), sizeof(rec));
    fs.FileClose(&f);
  }

  void DrawLineSeg(lv_coord_t x0, lv_coord_t y0, lv_coord_t x1, lv_coord_t y1, const lv_area_t* clipArea, lv_color_t col, lv_coord_t w) {
    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.color = col;
    dsc.width = w;
    dsc.opa = LV_OPA_COVER;
    dsc.round_start = 1;
    dsc.round_end = 1;
    const lv_point_t p0 {x0, y0};
    const lv_point_t p1 {x1, y1};
    lv_draw_line(&p0, &p1, clipArea, &dsc);
  }

  void DrawCircleFilled(lv_coord_t cx, lv_coord_t cy, lv_coord_t r, const lv_area_t* clipArea, lv_color_t fill, lv_coord_t bw = 0, lv_color_t bc = kColorBorder) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_color = fill;
    dsc.bg_opa = (bw > 0 && fill.full == 0 && bc.full != 0) ? LV_OPA_TRANSP : LV_OPA_COVER;
    dsc.border_width = bw;
    dsc.border_color = bc;
    dsc.border_opa = (bw > 0) ? LV_OPA_COVER : LV_OPA_TRANSP;
    const lv_area_t a {static_cast<lv_coord_t>(cx - r),
                       static_cast<lv_coord_t>(cy - r),
                       static_cast<lv_coord_t>(cx + r),
                       static_cast<lv_coord_t>(cy + r)};
    lv_draw_rect(&a, clipArea, &dsc);
  }

  void DrawRingOutline(lv_coord_t cx, lv_coord_t cy, lv_coord_t r, const lv_area_t* clipArea, lv_color_t bc, lv_coord_t bw) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.radius = LV_RADIUS_CIRCLE;
    dsc.bg_opa = LV_OPA_TRANSP;
    dsc.border_width = bw;
    dsc.border_color = bc;
    dsc.border_opa = LV_OPA_COVER;
    const lv_area_t a {static_cast<lv_coord_t>(cx - r),
                       static_cast<lv_coord_t>(cy - r),
                       static_cast<lv_coord_t>(cx + r),
                       static_cast<lv_coord_t>(cy + r)};
    lv_draw_rect(&a, clipArea, &dsc);
  }

  void DrawTriangle(const lv_point_t pts[3], const lv_area_t* clipArea, lv_color_t col) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = col;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.border_width = 0;
    lv_draw_triangle(pts, clipArea, &dsc);
  }

  int16_t WrapMinutes(float m) {
    int32_t v = static_cast<int32_t>(std::lround(m)) % 1440;
    if (v < 0) {
      v += 1440;
    }
    return static_cast<int16_t>(v);
  }

  lv_design_res_t DesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* screen = static_cast<SolarCompass*>(obj->user_data);
    if (screen != nullptr) {
      return screen->OnDesign(clipArea, mode);
    }
    return LV_DESIGN_RES_OK;
  }

  void EventCallback(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<SolarCompass*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }
}

uint16_t SolarCompass::DayOfYear(uint16_t year, uint8_t month, uint8_t day) {
  static constexpr uint16_t kPrefix[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  const uint8_t m = std::clamp<uint8_t>(month, 1, 12);
  const bool leap = ((year % 4U) == 0U && (year % 100U) != 0U) || ((year % 400U) == 0U);
  uint16_t doy = static_cast<uint16_t>(kPrefix[m - 1] + day);
  if (leap && m > 2U) {
    doy++;
  }
  return doy;
}

SolarCompass::SolarData SolarCompass::ComputeSolar(uint16_t doy, float hourLocal, float latDeg, int16_t solarOffsetMin) {
  SolarData out {};
  const float b = (2.0f * kPi / 365.0f) * (static_cast<float>(doy) - 81.0f);
  const float eotMin = 9.87f * std::sin(2.0f * b) - 7.53f * std::cos(b) - 1.5f * std::sin(b);
  const float declRad = -23.44f * kDegToRad * std::cos((2.0f * kPi / 365.0f) * (static_cast<float>(doy) + 10.0f));
  const float latRad = std::clamp(latDeg, -89.5f, 89.5f) * kDegToRad;

  const float solarHour = hourLocal + (static_cast<float>(solarOffsetMin) + eotMin) / 60.0f;
  const float hRad = 15.0f * kDegToRad * (solarHour - 12.0f);

  const float sinLat = std::sin(latRad);
  const float cosLat = std::cos(latRad);
  const float sinDecl = std::sin(declRad);
  const float cosDecl = std::cos(declRad);

  const float sinAlt = std::clamp(sinLat * sinDecl + cosLat * cosDecl * std::cos(hRad), -1.0f, 1.0f);
  const float altRad = std::asin(sinAlt);
  const float cosAlt = std::max(1e-5f, std::cos(altRad));

  const float sinAz = -cosDecl * std::sin(hRad) / cosAlt;
  const float cosAz = (sinDecl - sinAlt * sinLat) / (cosAlt * std::max(1e-5f, cosLat));
  float azDeg = std::atan2(sinAz, cosAz) * kRadToDeg;
  if (azDeg < 0.0f) {
    azDeg += 360.0f;
  }

  out.azimuthDeg = azDeg;
  out.altitudeDeg = altRad * kRadToDeg;

  // Offline sunrise/sunset using standard refraction altitude (-0.833 deg)
  const float cosH0 = (std::cos(90.833f * kDegToRad) - sinLat * sinDecl) / std::max(1e-5f, cosLat * cosDecl);
  if (cosH0 > -1.0f && cosH0 < 1.0f) {
    const float h0Deg = std::acos(cosH0) * kRadToDeg;
    const float noonMin = 720.0f - static_cast<float>(solarOffsetMin) - eotMin;
    out.sunriseMin = WrapMinutes(noonMin - 4.0f * h0Deg);
    out.sunsetMin = WrapMinutes(noonMin + 4.0f * h0Deg);
  }
  return out;
}

const char* SolarCompass::Cardinal16(float azDeg) {
  static constexpr const char* kDirs[16] =
    {"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE", "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
  int idx = static_cast<int>((azDeg + 11.25f) / 22.5f) % 16;
  if (idx < 0) {
    idx += 16;
  }
  return kDirs[idx];
}

void SolarCompass::FlushHaSync(Controllers::HomeAssistantService* haService, Controllers::FS& filesystem) {
  if (haService == nullptr || !haService->HasSolarSync()) {
    return;
  }
  const uint32_t ver = haService->GetSolarVersion();
  if (ver == sLastFlushedHaVersion) {
    return;
  }
  WriteFileConfig(filesystem, haService->GetSolarLatX10(), haService->GetSolarOffsetMin(), true);
  sLastFlushedHaVersion = ver;
}

SolarCompass::SolarCompass(Controllers::DateTime& dateTimeController,
                           Controllers::MotionController& motionController,
                           Controllers::MotorController& motorController,
                           Controllers::FS& filesystem,
                           Controllers::HomeAssistantService* haService,
                           Controllers::SimpleWeatherService* weatherService)
  : dateTime {dateTimeController},
    motion {motionController},
    motor {motorController},
    fs {filesystem},
    ha {haService},
    weather {weatherService} {
  LoadConfig();
  ApplyHaSyncIfNew(true);

  filterX = static_cast<int32_t>(motion.X()) * 16;
  filterY = static_cast<int32_t>(motion.Y()) * 16;
  lastFlat = (std::abs(motion.X()) <= 90 && std::abs(motion.Y()) <= 90);
  UpdateSolar(true);

  canvasObj = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_pos(canvasObj, 0, 0);
  lv_obj_set_size(canvasObj, 240, 240);
  lv_obj_set_click(canvasObj, true);
  canvasObj->user_data = this;
  lv_obj_set_design_cb(canvasObj, DesignCallback);
  lv_obj_set_event_cb(canvasObj, EventCallback);
  lv_obj_invalidate(canvasObj);

  taskRefresh = lv_task_create(RefreshTaskCallback, 150, LV_TASK_PRIO_LOW, this);
}

SolarCompass::~SolarCompass() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void SolarCompass::LoadConfig() {
  PersistedCompass rec {};
  if (ReadFileConfig(fs, rec)) {
    cfg.latX10 = rec.latX10;
    cfg.solarOffsetMin = rec.solarOffsetMin;
    cfg.haSynced = (rec.flags & 1U) != 0;
  }
  seenSolarVersion = sLastFlushedHaVersion;
}

void SolarCompass::SaveConfig() {
  WriteFileConfig(fs, cfg.latX10, cfg.solarOffsetMin, cfg.haSynced);
}

void SolarCompass::ApplyHaSyncIfNew(bool allowSave) {
  if (ha == nullptr || !ha->HasSolarSync()) {
    return;
  }
  const uint32_t ver = ha->GetSolarVersion();
  if (ver == seenSolarVersion) {
    return;
  }
  seenSolarVersion = ver;
  cfg.latX10 = ha->GetSolarLatX10();
  cfg.solarOffsetMin = ha->GetSolarOffsetMin();
  cfg.haSynced = true;
  if (allowSave) {
    SaveConfig();
    sLastFlushedHaVersion = ver;
  }
}

bool SolarCompass::UpdateSolar(bool force) {
  const uint8_t hr = dateTime.Hours();
  const uint8_t mn = dateTime.Minutes();
  const uint8_t dy = dateTime.Day();
  if (!force && hr == lastHour && mn == lastMin && dy == lastDay) {
    return false;
  }
  lastHour = hr;
  lastMin = mn;
  lastDay = dy;

  const uint16_t doy = DayOfYear(dateTime.Year(), static_cast<uint8_t>(dateTime.Month()), dy);
  solar = ComputeSolar(doy, static_cast<float>(hr) + static_cast<float>(mn) / 60.0f, static_cast<float>(cfg.latX10) / 10.0f, cfg.solarOffsetMin);

  // When using the active HA location, prefer HA's exact sun.sun rise/set times if present.
  if (cfg.haSynced && weather != nullptr) {
    if (const auto cur = weather->Current()) {
      if (cur->sunrise >= 0 && cur->sunrise < 1440) {
        solar.sunriseMin = cur->sunrise;
      }
      if (cur->sunset >= 0 && cur->sunset < 1440) {
        solar.sunsetMin = cur->sunset;
      }
    }
  }
  return true;
}

void SolarCompass::Refresh() {
  bool dirty = false;
  if (ha != nullptr && ha->HasSolarSync() && ha->GetSolarVersion() != seenSolarVersion) {
    ApplyHaSyncIfNew(true);
    UpdateSolar(true);
    dirty = true;
  } else {
    dirty = UpdateSolar(false);
  }

  if (currentView == View::Compass && solar.altitudeDeg > 0.0f) {
    filterX = (filterX + static_cast<int32_t>(motion.X()) * 16) / 2;
    filterY = (filterY + static_cast<int32_t>(motion.Y()) * 16) / 2;
    const int32_t ax = filterX / 16;
    const int32_t ay = filterY / 16;
    int32_t dx = (-ax * kMaxBubblePx) / 256;
    int32_t dy = (ay * kMaxBubblePx) / 256;
    const int32_t sq = dx * dx + dy * dy;
    if (sq > kMaxBubblePx * kMaxBubblePx) {
      const float inv = static_cast<float>(kMaxBubblePx) / std::sqrt(static_cast<float>(sq));
      dx = static_cast<int32_t>(static_cast<float>(dx) * inv);
      dy = static_cast<int32_t>(static_cast<float>(dy) * inv);
    }
    const bool flat = (std::abs(ax) <= 90 && std::abs(ay) <= 90);
    if (dx != lastBubbleDx || dy != lastBubbleDy || flat != lastFlat) {
      lastBubbleDx = static_cast<int8_t>(dx);
      lastBubbleDy = static_cast<int8_t>(dy);
      lastFlat = flat;
      dirty = true;
    }
  }

  if (dirty && canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

bool SolarCompass::OnButtonPushed() {
  if (currentView == View::Settings) {
    currentView = View::Compass;
    lv_obj_invalidate(canvasObj);
    return true;
  }
  return false;
}

void SolarCompass::OnEvent(lv_obj_t*, lv_event_t event) {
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

void SolarCompass::HandleTap(lv_coord_t x, lv_coord_t y) {
  if (currentView == View::Compass) {
    if (PointInArea(kAreaLatPill, x, y)) {
      motor.RunUiHaptic(10);
      currentView = View::Settings;
      lv_obj_invalidate(canvasObj);
    }
    return;
  }

  bool changed = false;
  if (PointInArea(kAreaLatM5, x, y)) {
    cfg.latX10 = static_cast<int16_t>(std::max(-800, static_cast<int>(cfg.latX10) - 50));
    changed = true;
  } else if (PointInArea(kAreaLatM1, x, y)) {
    cfg.latX10 = static_cast<int16_t>(std::max(-800, static_cast<int>(cfg.latX10) - 10));
    changed = true;
  } else if (PointInArea(kAreaLatVal, x, y)) {
    cfg.latX10 = static_cast<int16_t>(-cfg.latX10);
    changed = true;
  } else if (PointInArea(kAreaLatP1, x, y)) {
    cfg.latX10 = static_cast<int16_t>(std::min(800, static_cast<int>(cfg.latX10) + 10));
    changed = true;
  } else if (PointInArea(kAreaLatP5, x, y)) {
    cfg.latX10 = static_cast<int16_t>(std::min(800, static_cast<int>(cfg.latX10) + 50));
    changed = true;
  } else if (PointInArea(kAreaOffM60, x, y)) {
    cfg.solarOffsetMin = static_cast<int16_t>(std::max(-720, static_cast<int>(cfg.solarOffsetMin) - 60));
    changed = true;
  } else if (PointInArea(kAreaOff0, x, y)) {
    cfg.solarOffsetMin = 0;
    changed = true;
  } else if (PointInArea(kAreaOffP60, x, y)) {
    cfg.solarOffsetMin = static_cast<int16_t>(std::min(720, static_cast<int>(cfg.solarOffsetMin) + 60));
    changed = true;
  } else if (PointInArea(kAreaBack, x, y)) {
    motor.RunUiHaptic(10);
    currentView = View::Compass;
    lv_obj_invalidate(canvasObj);
    return;
  }

  if (changed) {
    motor.RunUiHaptic(10);
    cfg.haSynced = false; // Manual override while traveling
    SaveConfig();
    UpdateSolar(true);
    lv_obj_invalidate(canvasObj);
  }
}

lv_design_res_t SolarCompass::OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode) {
  if (mode == LV_DESIGN_COVER_CHK) {
    return LV_DESIGN_RES_COVER;
  }
  if (mode != LV_DESIGN_DRAW_MAIN || clipArea == nullptr) {
    return LV_DESIGN_RES_OK;
  }

  DrawFilledRect({0, 0, 239, 239}, clipArea, kColorBg, 0);

  if (currentView == View::Settings) {
    DrawSettingsView(clipArea);
  } else if (solar.altitudeDeg > 0.0f) {
    DrawCompassView(clipArea);
  } else {
    DrawNoSunView(clipArea);
  }
  return LV_DESIGN_RES_OK;
}

void SolarCompass::DrawCompassView(const lv_area_t* clipArea) {
  char buf[28];
  // Top bar: time + tappable lat pill
  std::snprintf(buf, sizeof(buf), "%02u:%02u", dateTime.Hours(), dateTime.Minutes());
  DrawFilledRect(kAreaTimePill, clipArea, kColorPanel, 7, 1, kColorBorder);
  DrawTextCenter(kAreaTimePill, clipArea, &jetbrains_mono_14, kColorWhite, buf);

  const int absLat = std::abs(static_cast<int>(std::lround(static_cast<float>(cfg.latX10) / 10.0f)));
  std::snprintf(buf, sizeof(buf), "%d\xc2\xb0%c", absLat, cfg.latX10 >= 0 ? 'N' : 'S');
  DrawFilledRect(kAreaLatPill, clipArea, kColorPanel, 7, 1, cfg.haSynced ? kColorCyan : kColorBorder);
  DrawTextCenter(kAreaLatPill, clipArea, &jetbrains_mono_14, kColorCyan, buf);

  // Outer compass disk + inner level ring
  DrawCircleFilled(kCx, kCy, kOuterR, clipArea, kColorPanel, 2, kColorBorder);
  DrawRingOutline(kCx, kCy, 16, clipArea, kColorBorder, 1);

  // Degree ticks rotated by -sunAzimuth so sun sits at 12 o'clock
  for (int deg = 0; deg < 360; deg += 15) {
    const float ang = (static_cast<float>(deg) - solar.azimuthDeg - 90.0f) * kDegToRad;
    const bool major = (deg % 90) == 0;
    const bool mid = (deg % 45) == 0;
    const float r0 = static_cast<float>(kTickR - (major ? 9 : (mid ? 6 : 3)));
    const float ca = std::cos(ang);
    const float sa = std::sin(ang);
    const lv_coord_t x0 = static_cast<lv_coord_t>(kCx + static_cast<int>(std::lround(ca * r0)));
    const lv_coord_t y0 = static_cast<lv_coord_t>(kCy + static_cast<int>(std::lround(sa * r0)));
    const lv_coord_t x1 = static_cast<lv_coord_t>(kCx + static_cast<int>(std::lround(ca * kTickR)));
    const lv_coord_t y1 = static_cast<lv_coord_t>(kCy + static_cast<int>(std::lround(sa * kTickR)));
    const lv_color_t col = major ? (deg == 0 ? kColorRed : kColorWhite) : (mid ? kColorMuted : LV_COLOR_MAKE(0x55, 0x5D, 0x6E));
    DrawLineSeg(x0, y0, x1, y1, clipArea, col, major ? 2 : 1);
  }

  // Cardinal labels
  static constexpr struct {
    int deg;
    const char* lbl;
  } kCards[4] = {{0, "N"}, {90, "E"}, {180, "S"}, {270, "W"}};
  for (const auto& c : kCards) {
    const float ang = (static_cast<float>(c.deg) - solar.azimuthDeg - 90.0f) * kDegToRad;
    const lv_coord_t lx = static_cast<lv_coord_t>(kCx + static_cast<int>(std::lround(std::cos(ang) * kLabelR)));
    const lv_coord_t ly = static_cast<lv_coord_t>(kCy + static_cast<int>(std::lround(std::sin(ang) * kLabelR)));
    DrawTextCenter({static_cast<lv_coord_t>(lx - 12),
                    static_cast<lv_coord_t>(ly - 10),
                    static_cast<lv_coord_t>(lx + 12),
                    static_cast<lv_coord_t>(ly + 10)},
                   clipArea,
                   (c.deg == 0) ? &jetbrains_mono_bold_20 : &jetbrains_mono_14,
                   (c.deg == 0) ? kColorRed : kColorWhite,
                   c.lbl);
  }

  // Red North pointer triangle
  const float angN = (-solar.azimuthDeg - 90.0f) * kDegToRad;
  const lv_point_t nPts[3] = {
    {static_cast<lv_coord_t>(kCx + static_cast<int>(std::lround(std::cos(angN) * 40.0f))),
     static_cast<lv_coord_t>(kCy + static_cast<int>(std::lround(std::sin(angN) * 40.0f)))},
    {static_cast<lv_coord_t>(kCx + static_cast<int>(std::lround(std::cos(angN + 2.4f) * 10.0f))),
     static_cast<lv_coord_t>(kCy + static_cast<int>(std::lround(std::sin(angN + 2.4f) * 10.0f)))},
    {static_cast<lv_coord_t>(kCx + static_cast<int>(std::lround(std::cos(angN - 2.4f) * 10.0f))),
     static_cast<lv_coord_t>(kCy + static_cast<int>(std::lround(std::sin(angN - 2.4f) * 10.0f)))},
  };
  DrawTriangle(nPts, clipArea, kColorRed);

  // Fixed amber SUN sighting pointer at 12 o'clock
  DrawLineSeg(kCx, kCy - 18, kCx, kCy - kOuterR - 5, clipArea, kColorAmber, 2);
  const lv_point_t sPts[3] = {
    {kCx, static_cast<lv_coord_t>(kCy - kOuterR - 12)},
    {static_cast<lv_coord_t>(kCx - 6), static_cast<lv_coord_t>(kCy - kOuterR - 1)},
    {static_cast<lv_coord_t>(kCx + 6), static_cast<lv_coord_t>(kCy - kOuterR - 1)},
  };
  DrawTriangle(sPts, clipArea, kColorAmber);

  // Live center bubble level dot (green when flat)
  DrawCircleFilled(static_cast<lv_coord_t>(kCx + lastBubbleDx),
                   static_cast<lv_coord_t>(kCy + lastBubbleDy),
                   5,
                   clipArea,
                   lastFlat ? kColorGreen : kColorAmber);

  // Bottom bar: SUN azimuth + altitude
  const int azInt = static_cast<int>(std::lround(solar.azimuthDeg)) % 360;
  const int altInt = static_cast<int>(std::lround(solar.altitudeDeg));
  std::snprintf(buf, sizeof(buf), "SUN %03d\xc2\xb0 %s | +%d\xc2\xb0", azInt, Cardinal16(solar.azimuthDeg), altInt);
  DrawFilledRect({8, 200, 232, 232}, clipArea, kColorPanel, 9, 1, kColorBorder);
  DrawTextCenter({8, 200, 232, 232}, clipArea, &jetbrains_mono_14, kColorAmber, buf);
}

void SolarCompass::DrawNoSunView(const lv_area_t* clipArea) {
  char buf[28];
  std::snprintf(buf, sizeof(buf), "%02u:%02u", dateTime.Hours(), dateTime.Minutes());
  DrawFilledRect(kAreaTimePill, clipArea, kColorPanel, 7, 1, kColorBorder);
  DrawTextCenter(kAreaTimePill, clipArea, &jetbrains_mono_14, kColorWhite, buf);

  const int absLat = std::abs(static_cast<int>(std::lround(static_cast<float>(cfg.latX10) / 10.0f)));
  std::snprintf(buf, sizeof(buf), "%d\xc2\xb0%c", absLat, cfg.latX10 >= 0 ? 'N' : 'S');
  DrawFilledRect(kAreaLatPill, clipArea, kColorPanel, 7, 1, cfg.haSynced ? kColorIndigo : kColorBorder);
  DrawTextCenter(kAreaLatPill, clipArea, &jetbrains_mono_14, kColorIndigo, buf);

  DrawFilledRect({12, 48, 228, 188}, clipArea, kColorIndigoBg, 14, 2, kColorIndigo);
  DrawTextCenter({12, 60, 228, 86}, clipArea, &jetbrains_mono_bold_20, kColorIndigo, Symbols::moon);
  DrawTextCenter({12, 88, 228, 114}, clipArea, &jetbrains_mono_bold_20, kColorWhite, "NO SUN");
  std::snprintf(buf, sizeof(buf), "Below horizon (%d\xc2\xb0)", static_cast<int>(std::lround(solar.altitudeDeg)));
  DrawTextCenter({12, 116, 228, 138}, clipArea, &jetbrains_mono_14, kColorMuted, buf);

  if (solar.sunriseMin >= 0 && solar.sunsetMin >= 0) {
    std::snprintf(buf,
                  sizeof(buf),
                  "Rise %02d:%02d Set %02d:%02d",
                  solar.sunriseMin / 60,
                  solar.sunriseMin % 60,
                  solar.sunsetMin / 60,
                  solar.sunsetMin % 60);
    DrawTextCenter({14, 148, 226, 174}, clipArea, &jetbrains_mono_14, kColorCyan, buf);
  } else {
    DrawTextCenter({14, 148, 226, 174}, clipArea, &jetbrains_mono_14, kColorCyan, "Polar night");
  }

  DrawFilledRect({8, 200, 232, 232}, clipArea, kColorPanel, 9, 1, kColorBorder);
  DrawTextCenter({8, 200, 232, 232}, clipArea, &jetbrains_mono_14, kColorMuted, "Tap latitude to edit");
}

void SolarCompass::DrawSettingsView(const lv_area_t* clipArea) {
  DrawTextCenter({10, 6, 230, 32}, clipArea, &jetbrains_mono_bold_20, kColorAmber, "COMPASS SET");

  DrawFilledRect({10, 42, 230, 114}, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter({12, 46, 228, 64}, clipArea, &jetbrains_mono_14, kColorMuted, "LATITUDE (tap N/S)");
  DrawFilledRect(kAreaLatM5, clipArea, kColorPanel, 8, 1, kColorCyan);
  DrawTextCenter(kAreaLatM5, clipArea, &jetbrains_mono_14, kColorCyan, "-5");
  DrawFilledRect(kAreaLatM1, clipArea, kColorPanel, 8, 1, kColorBorder);
  DrawTextCenter(kAreaLatM1, clipArea, &jetbrains_mono_14, kColorWhite, "-1");

  char buf[28];
  const int absLat = std::abs(static_cast<int>(std::lround(static_cast<float>(cfg.latX10) / 10.0f)));
  std::snprintf(buf, sizeof(buf), "%d\xc2\xb0%c", absLat, cfg.latX10 >= 0 ? 'N' : 'S');
  DrawTextCenter(kAreaLatVal, clipArea, &jetbrains_mono_bold_20, kColorWhite, buf);

  DrawFilledRect(kAreaLatP1, clipArea, kColorPanel, 8, 1, kColorBorder);
  DrawTextCenter(kAreaLatP1, clipArea, &jetbrains_mono_14, kColorWhite, "+1");
  DrawFilledRect(kAreaLatP5, clipArea, kColorPanel, 8, 1, kColorCyan);
  DrawTextCenter(kAreaLatP5, clipArea, &jetbrains_mono_14, kColorCyan, "+5");

  DrawFilledRect({10, 124, 230, 188}, clipArea, kColorPanel, 10, 1, kColorBorder);
  std::snprintf(buf, sizeof(buf), "OFFSET: %+dm%s", cfg.solarOffsetMin, cfg.haSynced ? " (HA)" : "");
  DrawTextCenter({12, 128, 228, 146}, clipArea, &jetbrains_mono_14, cfg.haSynced ? kColorCyan : kColorMuted, buf);

  DrawFilledRect(kAreaOffM60, clipArea, kColorPanel, 8, 1, kColorBorder);
  DrawTextCenter(kAreaOffM60, clipArea, &jetbrains_mono_14, kColorWhite, "-1h");
  DrawFilledRect(kAreaOff0, clipArea, cfg.solarOffsetMin == 0 ? kColorGreenBg : kColorPanel, 8, cfg.solarOffsetMin == 0 ? 2 : 1, cfg.solarOffsetMin == 0 ? kColorGreen : kColorBorder);
  DrawTextCenter(kAreaOff0, clipArea, &jetbrains_mono_14, cfg.solarOffsetMin == 0 ? kColorGreen : kColorMuted, "0m");
  DrawFilledRect(kAreaOffP60, clipArea, kColorPanel, 8, 1, kColorBorder);
  DrawTextCenter(kAreaOffP60, clipArea, &jetbrains_mono_14, kColorWhite, "+1h");

  DrawFilledRect(kAreaBack, clipArea, kColorPanel, 10, 1, kColorBorder);
  DrawTextCenter(kAreaBack, clipArea, &jetbrains_mono_14, kColorWhite, "BACK");
}
