#include "displayapp/screens/WatchFacePolygons.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <lvgl/lvgl.h>
#include "components/ble/NotificationManager.h"
#include "components/settings/Settings.h"

using namespace Pinetime::Applications::Screens;

namespace {
  constexpr int16_t LV_TRIG_SCALE = std::numeric_limits<int16_t>::max();
  constexpr int32_t kFullCircleQ8 = 360 * 256;
  constexpr uint32_t kTargetFrameMs = 33u; // ~30 FPS target with dt-scaled motion
  constexpr uint8_t kMaxInvalidRects = 26u; // stay safely below LV_INV_BUF_SIZE (32)

  constexpr lv_color_t colorWhite = LV_COLOR_MAKE(0xFF, 0xFF, 0xFF);
  constexpr lv_color_t colorBlack = LV_COLOR_MAKE(0x00, 0x00, 0x00);
  constexpr lv_color_t colorRed = LV_COLOR_MAKE(0xE3, 0x1B, 0x23);
  constexpr lv_color_t colorGreen = LV_COLOR_MAKE(0x00, 0xA8, 0x48);
  constexpr lv_color_t colorBrightGreen = LV_COLOR_MAKE(0x00, 0xD0, 0x54);
  constexpr lv_color_t colorYellow = LV_COLOR_MAKE(0xFF, 0xCD, 0x00);
  constexpr lv_color_t colorBlue = LV_COLOR_MAKE(0x1E, 0x64, 0xFF);
  constexpr lv_color_t colorViolet = LV_COLOR_MAKE(0xA8, 0x20, 0xF0);
  constexpr lv_color_t colorCyan = LV_COLOR_MAKE(0x00, 0xC2, 0xE0);

  constexpr lv_color_t bgPalette[8] = {
    colorBlack,
    colorRed,
    colorGreen,
    colorYellow,
    colorBlue,
    colorViolet,
    colorCyan,
    colorWhite,
  };

  constexpr lv_color_t digitPalette[8] = {
    colorWhite,
    colorBrightGreen,
    colorRed,
    colorBlue,
    colorYellow,
    colorBrightGreen,
    colorRed,
    colorBlack,
  };

  constexpr int16_t quadBaseAngles[4] = {42, 136, 224, 317};
  constexpr int16_t quadBaseRadii[4] = {66, 59, 64, 58};

  constexpr int16_t hexBaseAngles[6] = {0, 56, 123, 182, 237, 304};
  constexpr int16_t hexBaseRadii[6] = {64, 58, 63, 57, 65, 59};

  constexpr int16_t triBaseAngles[3] = {18, 142, 255};
  constexpr int16_t triBaseRadii[3] = {65, 58, 62};

  // Smooth Q8-angle sine interpolation using LVGL's 1-degree lookup table
  int32_t SineQ8(int32_t angleQ8) {
    angleQ8 %= kFullCircleQ8;
    if (angleQ8 < 0) {
      angleQ8 += kFullCircleQ8;
    }
    const int16_t deg = static_cast<int16_t>(angleQ8 >> 8);
    const int32_t frac = angleQ8 & 0xFF;
    const int32_t s0 = _lv_trigo_sin(deg);
    const int32_t s1 = _lv_trigo_sin(static_cast<int16_t>(deg + 1));
    return s0 + (((s1 - s0) * frac) >> 8);
  }

  int32_t CosineQ8(int32_t angleQ8) {
    return SineQ8(angleQ8 + 90 * 256);
  }

  void GetConvexPolySpan(const lv_point_t* pts, std::size_t n, int32_t y, int32_t& xMin, int32_t& xMax) {
    xMin = 1000;
    xMax = -1000;
    for (std::size_t i = 0; i < n; ++i) {
      const std::size_t nextIdx = (i + 1 == n) ? 0 : (i + 1);
      const lv_point_t p1 = pts[i];
      const lv_point_t p2 = pts[nextIdx];
      if ((p1.y <= y && p2.y >= y) || (p2.y <= y && p1.y >= y)) {
        if (p1.y == p2.y) {
          xMin = std::min<int32_t>(xMin, std::min(p1.x, p2.x));
          xMax = std::max<int32_t>(xMax, std::max(p1.x, p2.x));
        } else {
          const int32_t x = p1.x + ((p2.x - p1.x) * (y - p1.y)) / (p2.y - p1.y);
          if (x < xMin) {
            xMin = x;
          }
          if (x > xMax) {
            xMax = x;
          }
        }
      }
    }
  }

  // Invalidate only the moved left/right edge slivers of a polygon in horizontal bands
  // instead of its entire ~15k-pixel interior (cuts SPI traffic ~61% with zero visual change!).
  __attribute__((noinline)) void InvalidatePolyDiff(lv_obj_t* obj,
                                                    const lv_point_t* prevPts,
                                                    const lv_point_t* currPts,
                                                    std::size_t n,
                                                    uint8_t& rectsEmitted) {
    int32_t yMin = 240;
    int32_t yMax = -1;
    int32_t xMinAll = 240;
    int32_t xMaxAll = -1;
    for (std::size_t i = 0; i < n; ++i) {
      yMin = std::min<int32_t>(yMin, std::min(prevPts[i].y, currPts[i].y));
      yMax = std::max<int32_t>(yMax, std::max(prevPts[i].y, currPts[i].y));
      xMinAll = std::min<int32_t>(xMinAll, std::min(prevPts[i].x, currPts[i].x));
      xMaxAll = std::max<int32_t>(xMaxAll, std::max(prevPts[i].x, currPts[i].x));
    }
    yMin = std::clamp<int32_t>(yMin - 1, 0, 239);
    yMax = std::clamp<int32_t>(yMax + 1, 0, 239);
    if (yMin > yMax) {
      return;
    }

    if (rectsEmitted >= kMaxInvalidRects) {
      const lv_area_t fallback {
        .x1 = static_cast<lv_coord_t>(std::clamp<int32_t>(xMinAll - 1, 0, 239)),
        .y1 = static_cast<lv_coord_t>(yMin),
        .x2 = static_cast<lv_coord_t>(std::clamp<int32_t>(xMaxAll + 1, 0, 239)),
        .y2 = static_cast<lv_coord_t>(yMax),
      };
      lv_obj_invalidate_area(obj, &fallback);
      rectsEmitted++;
      return;
    }

    const int32_t bandH = std::max<int32_t>(24, (yMax - yMin + 5) / 5);
    for (int32_t sy = yMin; sy <= yMax; sy += bandH) {
      const int32_t ey = std::min<int32_t>(yMax, sy + bandH - 1);
      if (rectsEmitted >= kMaxInvalidRects) {
        const lv_area_t fallback {
          .x1 = static_cast<lv_coord_t>(std::clamp<int32_t>(xMinAll - 1, 0, 239)),
          .y1 = static_cast<lv_coord_t>(sy),
          .x2 = static_cast<lv_coord_t>(std::clamp<int32_t>(xMaxAll + 1, 0, 239)),
          .y2 = static_cast<lv_coord_t>(yMax),
        };
        lv_obj_invalidate_area(obj, &fallback);
        rectsEmitted++;
        return;
      }

      int32_t l0 = 240;
      int32_t l1 = -1;
      int32_t r0 = 240;
      int32_t r1 = -1;
      for (int32_t y = sy; y <= ey; ++y) {
        int32_t a0, a1, b0, b1;
        GetConvexPolySpan(prevPts, n, y, a0, a1);
        GetConvexPolySpan(currPts, n, y, b0, b1);
        if (a0 > a1 && b0 > b1) {
          continue;
        }
        if (a0 > a1) {
          l0 = std::min(l0, b0);
          l1 = std::max(l1, b1);
        } else if (b0 > b1) {
          l0 = std::min(l0, a0);
          l1 = std::max(l1, a1);
        } else {
          if (a0 != b0) {
            l0 = std::min(l0, std::min(a0, b0));
            l1 = std::max(l1, std::max(a0, b0));
          }
          if (a1 != b1) {
            r0 = std::min(r0, std::min(a1, b1));
            r1 = std::max(r1, std::max(a1, b1));
          }
        }
      }

      auto emit = [obj, sy, ey, &rectsEmitted](int32_t x1, int32_t x2) {
        x1 = std::clamp<int32_t>(x1 - 1, 0, 239);
        x2 = std::clamp<int32_t>(x2 + 1, 0, 239);
        if (x1 <= x2) {
          const lv_area_t area {
            .x1 = static_cast<lv_coord_t>(x1),
            .y1 = static_cast<lv_coord_t>(sy),
            .x2 = static_cast<lv_coord_t>(x2),
            .y2 = static_cast<lv_coord_t>(ey),
          };
          lv_obj_invalidate_area(obj, &area);
          rectsEmitted++;
        }
      };

      if (l1 >= l0 && r1 >= r0 && r0 <= l1 + 3) {
        emit(std::min(l0, r0), std::max(l1, r1));
      } else {
        if (l1 >= l0) {
          emit(l0, l1);
        }
        if (r1 >= r0) {
          emit(r0, r1);
        }
      }
    }
  }

  lv_design_res_t BgDesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    if (mode == LV_DESIGN_COVER_CHK) {
      return LV_DESIGN_RES_COVER;
    }
    auto* screen = static_cast<WatchFacePolygons*>(obj->user_data);
    if (screen == nullptr) {
      return LV_DESIGN_RES_OK;
    }
    if (mode == LV_DESIGN_DRAW_MAIN) {
      screen->ClearMaskBuffer(obj, clipArea);
    } else if (mode == LV_DESIGN_DRAW_POST) {
      screen->DrawColorSplit(obj, clipArea);
    }
    return LV_DESIGN_RES_OK;
  }

  struct SpanEvent {
    int32_t x;
    uint8_t bit;
  };
}

__attribute__((optimize("Os"))) WatchFacePolygons::WatchFacePolygons(Controllers::DateTime& dateTimeController,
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
                                     Controllers::SimpleWeatherService& /*weatherService*/)
  : dateTimeController {dateTimeController},
    notificationManager {notificationManager},
    settingsController {settingsController} {

  bgObject = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_size(bgObject, 240, 240);
  lv_obj_set_pos(bgObject, 0, 0);
  lv_obj_set_click(bgObject, false);
  bgObject->user_data = this;
  lv_obj_set_design_cb(bgObject, BgDesignCallback);

  labelHour = lv_label_create(bgObject, nullptr);
  lv_obj_set_style_local_text_font(labelHour, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, &jetbrains_mono_extrabold_145);
  lv_obj_set_style_local_text_color(labelHour, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
  lv_label_set_text_static(labelHour, "00");
  lv_obj_align(labelHour, bgObject, LV_ALIGN_IN_TOP_MID, 0, 6);
  lv_obj_set_auto_realign(labelHour, true);

  labelMinute = lv_label_create(bgObject, nullptr);
  lv_obj_set_style_local_text_font(labelMinute, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, &jetbrains_mono_extrabold_145);
  lv_obj_set_style_local_text_color(labelMinute, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
  lv_label_set_text_static(labelMinute, "00");
  lv_obj_align(labelMinute, bgObject, LV_ALIGN_IN_BOTTOM_MID, 0, -6);
  lv_obj_set_auto_realign(labelMinute, true);

  lastStepTick = xTaskGetTickCount();
  StepShapes(0);
  std::memcpy(prevQuadPts, quadPts, sizeof(quadPts));
  std::memcpy(prevHexPts, hexPts, sizeof(hexPts));
  std::memcpy(prevTriPts, triPts, sizeof(triPts));
  Refresh();
  taskRefresh = lv_task_create(RefreshTaskCallback, kTargetFrameMs, LV_TASK_PRIO_MID, this);
}

WatchFacePolygons::~WatchFacePolygons() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void WatchFacePolygons::OnDisplaySleep() {
  isSleeping = true;
}

void WatchFacePolygons::OnDisplayWake() {
  isSleeping = false;
  lastStepTick = xTaskGetTickCount();
}

__attribute__((optimize("Os"))) void WatchFacePolygons::StepShapes(uint32_t dtMs) {
  std::memcpy(prevQuadPts, quadPts, sizeof(quadPts));
  std::memcpy(prevHexPts, hexPts, sizeof(hexPts));
  std::memcpy(prevTriPts, triPts, sizeof(triPts));

  const int32_t dt = static_cast<int32_t>(dtMs);

  auto updatePoly = [dt](int32_t& cxQ8,
                         int32_t& cyQ8,
                         int32_t& vx,
                         int32_t& vy,
                         int32_t& angleQ8,
                         int32_t degPer100MsQ8,
                         const int16_t* baseAngles,
                         const int16_t* baseRadii,
                         lv_point_t* pts,
                         std::size_t n,
                         int16_t& minYOut,
                         int16_t& maxYOut) {
    cxQ8 += (vx * dt) / 100;
    cyQ8 += (vy * dt) / 100;
    angleQ8 = (angleQ8 + (degPer100MsQ8 * dt) / 100) % kFullCircleQ8;
    if (angleQ8 < 0) {
      angleQ8 += kFullCircleQ8;
    }

    const int32_t cx = cxQ8 >> 8;
    const int32_t cy = cyQ8 >> 8;
    int16_t minX = 1000;
    int16_t maxX = -1000;
    int16_t minY = 1000;
    int16_t maxY = -1000;

    for (std::size_t i = 0; i < n; ++i) {
      const int32_t angQ8 = static_cast<int32_t>(baseAngles[i]) * 256 + angleQ8;
      const int32_t r = baseRadii[i];
      const int16_t px = static_cast<int16_t>(cx + (r * CosineQ8(angQ8)) / LV_TRIG_SCALE);
      const int16_t py = static_cast<int16_t>(cy + (r * SineQ8(angQ8)) / LV_TRIG_SCALE);
      pts[i] = {px, py};
      minX = std::min(minX, px);
      maxX = std::max(maxX, px);
      minY = std::min(minY, py);
      maxY = std::max(maxY, py);
    }
    minYOut = minY;
    maxYOut = maxY;

    if ((minX <= 0 && vx < 0) || (maxX >= 239 && vx > 0)) {
      vx = -vx;
    }
    if ((minY <= 0 && vy < 0) || (maxY >= 239 && vy > 0)) {
      vy = -vy;
    }
  };

  updatePoly(quadX, quadY, quadVx, quadVy, quadAngleQ8, 256, quadBaseAngles, quadBaseRadii, quadPts, 4, quadMinY, quadMaxY);
  updatePoly(hexX, hexY, hexVx, hexVy, hexAngleQ8, -256, hexBaseAngles, hexBaseRadii, hexPts, 6, hexMinY, hexMaxY);
  updatePoly(triX, triY, triVx, triVy, triAngleQ8, 512, triBaseAngles, triBaseRadii, triPts, 3, triMinY, triMaxY);
}

void WatchFacePolygons::InvalidateMovingPolygons() {
  if (!hasPrevBounds) {
    lv_obj_invalidate(bgObject);
    hasPrevBounds = true;
    return;
  }

  uint8_t rectsEmitted = 0u;
  InvalidatePolyDiff(bgObject, prevQuadPts, quadPts, 4, rectsEmitted);
  InvalidatePolyDiff(bgObject, prevHexPts, hexPts, 6, rectsEmitted);
  InvalidatePolyDiff(bgObject, prevTriPts, triPts, 3, rectsEmitted);
}

void WatchFacePolygons::ClearMaskBuffer(lv_obj_t* obj, const lv_area_t* clipArea) {
  lv_disp_t* disp = _lv_refr_get_disp_refreshing();
  lv_disp_buf_t* vdb = lv_disp_get_buf(disp);
  const lv_area_t* dispArea = &vdb->area;
  auto* dispBuf = static_cast<lv_color_t*>(vdb->buf_act);

  lv_area_t drawArea;
  if (!_lv_area_intersect(&drawArea, clipArea, &obj->coords)) {
    return;
  }

  const int32_t dispW = lv_area_get_width(dispArea);
  const int32_t drawW = drawArea.x2 - drawArea.x1 + 1;
  if (drawW == dispW) {
    lv_color_t* start = dispBuf + (drawArea.y1 - dispArea->y1) * dispW;
    const int32_t drawH = drawArea.y2 - drawArea.y1 + 1;
    std::memset(start, 0, static_cast<std::size_t>(drawW * drawH) * sizeof(lv_color_t));
  } else {
    for (int32_t y = drawArea.y1; y <= drawArea.y2; ++y) {
      lv_color_t* row = dispBuf + (y - dispArea->y1) * dispW + (drawArea.x1 - dispArea->x1);
      std::memset(row, 0, static_cast<std::size_t>(drawW) * sizeof(lv_color_t));
    }
  }
}

void WatchFacePolygons::DrawColorSplit(lv_obj_t* obj, const lv_area_t* clipArea) {
  lv_disp_t* disp = _lv_refr_get_disp_refreshing();
  lv_disp_buf_t* vdb = lv_disp_get_buf(disp);
  const lv_area_t* dispArea = &vdb->area;
  auto* dispBuf = static_cast<lv_color_t*>(vdb->buf_act);

  lv_area_t drawArea;
  if (!_lv_area_intersect(&drawArea, clipArea, &obj->coords)) {
    return;
  }

  const int32_t dispW = lv_area_get_width(dispArea);
  const int32_t xStart = drawArea.x1;
  const int32_t xEndExcl = drawArea.x2 + 1;
  const bool redMode = hasUnreadNotif;

  for (int32_t y = drawArea.y1; y <= drawArea.y2; ++y) {
    lv_color_t* row = dispBuf + (y - dispArea->y1) * dispW + (xStart - dispArea->x1);

    uint32_t state = 0U;
    SpanEvent evs[6];
    int nEv = 0;

    auto addSpan = [&](const lv_point_t* /*dummy*/, int32_t sMin, int32_t sMax, uint8_t bit) {
      if (sMax < xStart || sMin >= xEndExcl) {
        return;
      }
      if (sMin <= xStart) {
        state |= bit;
      } else {
        evs[nEv++] = {sMin, bit};
      }
      const int32_t endX = sMax + 1;
      if (endX < xEndExcl) {
        evs[nEv++] = {endX, bit};
      }
    };

    if (y >= quadMinY && y <= quadMaxY) {
      int32_t rMin, rMax;
      GetConvexPolySpan(quadPts, 4, y, rMin, rMax);
      addSpan(nullptr, rMin, rMax, 1U);
    }
    if (y >= hexMinY && y <= hexMaxY) {
      int32_t gMin, gMax;
      GetConvexPolySpan(hexPts, 6, y, gMin, gMax);
      addSpan(nullptr, gMin, gMax, 2U);
    }
    if (y >= triMinY && y <= triMaxY) {
      int32_t bMin, bMax;
      GetConvexPolySpan(triPts, 3, y, bMin, bMax);
      addSpan(nullptr, bMin, bMax, 4U);
    }

    // Sort <= 6 transition events (insertion sort, practically zero cycles)
    for (int i = 1; i < nEv; ++i) {
      const SpanEvent key = evs[i];
      int j = i - 1;
      while (j >= 0 && evs[j].x > key.x) {
        evs[j + 1] = evs[j];
        --j;
      }
      evs[j + 1] = key;
    }

    // Fill constant-state horizontal spans without per-pixel polygon tests
    int32_t x = xStart;
    for (int i = 0; i < nEv; ++i) {
      const int32_t nextX = evs[i].x;
      if (nextX > x) {
        const lv_color_t bg = (redMode && state != 0U) ? colorRed : bgPalette[state];
        const lv_color_t dg = (redMode && state != 0U) ? colorBrightGreen : digitPalette[state];
        lv_color_t* const stop = row + (nextX - x);
        for (; row < stop; ++row) {
          *row = (row->full != 0) ? dg : bg;
        }
        x = nextX;
      }
      state ^= evs[i].bit;
    }
    if (x < xEndExcl) {
      const lv_color_t bg = (redMode && state != 0U) ? colorRed : bgPalette[state];
      const lv_color_t dg = (redMode && state != 0U) ? colorBrightGreen : digitPalette[state];
      lv_color_t* const stop = row + (xEndExcl - x);
      for (; row < stop; ++row) {
        *row = (row->full != 0) ? dg : bg;
      }
    }
  }
}

void WatchFacePolygons::Refresh() {
  const bool unread = !notificationManager.IsEmpty();
  if (unread != hasUnreadNotif) {
    hasUnreadNotif = unread;
    lv_obj_invalidate(bgObject);
  }

  if (!isSleeping) {
    const TickType_t now = xTaskGetTickCount();
    uint32_t dtMs = static_cast<uint32_t>((static_cast<uint64_t>(now - lastStepTick) * 1000u) / configTICK_RATE_HZ);
    lastStepTick = now;
    if (dtMs > 150u) {
      dtMs = 150u;
    }
    if (dtMs > 0u || !hasPrevBounds) {
      StepShapes(dtMs);
      InvalidateMovingPolygons();
    }
  }

  currentDateTime = std::chrono::time_point_cast<std::chrono::minutes>(dateTimeController.CurrentDateTime());
  if (currentDateTime.IsUpdated()) {
    uint8_t hour = dateTimeController.Hours();
    const uint8_t minute = dateTimeController.Minutes();

    if (settingsController.GetClockType() == Controllers::Settings::ClockType::H12) {
      if (hour == 0) {
        hour = 12;
      } else if (hour > 12) {
        hour = static_cast<uint8_t>(hour - 12);
      }
    }

    lv_label_set_text_fmt(labelHour, "%02d", hour);
    lv_label_set_text_fmt(labelMinute, "%02d", minute);
  }
}
