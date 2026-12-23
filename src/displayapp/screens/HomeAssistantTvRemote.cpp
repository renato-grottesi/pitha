#include "displayapp/screens/HomeAssistantTvRemote.h"

#include <algorithm>
#include <cstring>

using namespace Pinetime::Applications::Screens;

namespace {
  using TvButton = Pinetime::Controllers::HomeAssistantService::TvButton;

  constexpr lv_coord_t kMargin = 8;
  constexpr lv_coord_t kGap = 8;
  constexpr lv_coord_t kCellSize = 69; // 8 + 69 + 8 + 69 + 8 + 69 + 9 = 240
  constexpr uint32_t kMorphStartMs = 250u;
  constexpr uint32_t kHoldTriggerMs = 750u;

  constexpr lv_color_t kBg = LV_COLOR_MAKE(0x00, 0x00, 0x00);
  constexpr lv_color_t kWhite = LV_COLOR_MAKE(0xEB, 0xF2, 0xF8);
  constexpr lv_color_t kCyan = LV_COLOR_MAKE(0x00, 0xD7, 0xF5);
  constexpr lv_color_t kCyanBright = LV_COLOR_MAKE(0x78, 0xF4, 0xFF);
  constexpr lv_color_t kCyanBg = LV_COLOR_MAKE(0x06, 0x1A, 0x20);
  constexpr lv_color_t kCyanTrack = LV_COLOR_MAKE(0x0E, 0x3A, 0x46);
  constexpr lv_color_t kPower = LV_COLOR_MAKE(0xFF, 0x6E, 0x40);
  constexpr lv_color_t kMute = LV_COLOR_MAKE(0xFF, 0x56, 0x6A);
  constexpr lv_color_t kMuteBright = LV_COLOR_MAKE(0xFF, 0x6E, 0x80);
  constexpr lv_color_t kMuteBg = LV_COLOR_MAKE(0x1C, 0x0C, 0x10);
  constexpr lv_color_t kMuteTrack = LV_COLOR_MAKE(0x40, 0x1A, 0x20);
  constexpr lv_color_t kAmber = LV_COLOR_MAKE(0xFF, 0xC1, 0x07);
  constexpr lv_color_t kAmberBright = LV_COLOR_MAKE(0xFF, 0xDF, 0x6B);
  constexpr lv_color_t kAmberBg = LV_COLOR_MAKE(0x21, 0x18, 0x04);
  constexpr lv_color_t kAmberTrack = LV_COLOR_MAKE(0x4A, 0x37, 0x08);
  constexpr lv_color_t kBorderDim = LV_COLOR_MAKE(0x30, 0x36, 0x3E);
  constexpr lv_color_t kBorderMid = LV_COLOR_MAKE(0x3C, 0x44, 0x4E);
  constexpr lv_color_t kBorderBack = LV_COLOR_MAKE(0x48, 0x50, 0x5E);
  constexpr lv_color_t kMini = LV_COLOR_MAKE(0x80, 0x8A, 0x98);
  constexpr lv_color_t kPressFill = LV_COLOR_MAKE(0x14, 0x1A, 0x22);

  constexpr TvButton kCellToButton[9] = {
    TvButton::VolUp,
    TvButton::ArrowUp,
    TvButton::Power,
    TvButton::ArrowLeft,
    TvButton::Select,
    TvButton::ArrowRight,
    TvButton::VolDown,
    TvButton::ArrowDown,
    TvButton::Back,
  };

  lv_area_t CellArea(int8_t idx) {
    const lv_coord_t col = static_cast<lv_coord_t>(idx % 3);
    const lv_coord_t row = static_cast<lv_coord_t>(idx / 3);
    const lv_coord_t x1 = static_cast<lv_coord_t>(kMargin + col * (kCellSize + kGap));
    const lv_coord_t y1 = static_cast<lv_coord_t>(kMargin + row * (kCellSize + kGap));
    return {x1, y1, static_cast<lv_coord_t>(x1 + kCellSize - 1), static_cast<lv_coord_t>(y1 + kCellSize - 1)};
  }

  int8_t HitTestCell(lv_coord_t x, lv_coord_t y) {
    for (int8_t i = 0; i < 9; ++i) {
      const lv_area_t a = CellArea(i);
      if (x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2) {
        return i;
      }
    }
    return -1;
  }

  void DrawBox(const lv_area_t& a, const lv_area_t* clip, lv_color_t bg, bool fill, lv_color_t border, lv_coord_t r, lv_coord_t bw) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = bg;
    dsc.bg_opa = fill ? LV_OPA_COVER : LV_OPA_TRANSP;
    dsc.radius = r;
    dsc.border_width = bw;
    dsc.border_color = border;
    dsc.border_opa = LV_OPA_COVER;
    lv_draw_rect(&a, clip, &dsc);
  }

  void DrawLineSeg(lv_coord_t x1, lv_coord_t y1, lv_coord_t x2, lv_coord_t y2, const lv_area_t* clip, lv_color_t col, lv_coord_t w) {
    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.color = col;
    dsc.width = w;
    dsc.round_start = 1;
    dsc.round_end = 1;
    const lv_point_t p1 {x1, y1};
    const lv_point_t p2 {x2, y2};
    lv_draw_line(&p1, &p2, clip, &dsc);
  }

  void DrawSolidRect(lv_coord_t x1, lv_coord_t y1, lv_coord_t x2, lv_coord_t y2, const lv_area_t* clip, lv_color_t col, lv_coord_t r = 0) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = col;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.radius = r;
    const lv_area_t a {x1, y1, x2, y2};
    lv_draw_rect(&a, clip, &dsc);
  }

  void DrawChevron(lv_coord_t cx, lv_coord_t cy, int8_t dir, const lv_area_t* clip, lv_color_t col) {
    // dir: 0=up, 1=left, 2=right, 3=down
    if (dir == 0) {
      DrawLineSeg(cx - 9, cy + 4, cx, cy - 5, clip, col, 3);
      DrawLineSeg(cx, cy - 5, cx + 9, cy + 4, clip, col, 3);
    } else if (dir == 3) {
      DrawLineSeg(cx - 9, cy - 4, cx, cy + 5, clip, col, 3);
      DrawLineSeg(cx, cy + 5, cx + 9, cy - 4, clip, col, 3);
    } else if (dir == 1) {
      DrawLineSeg(cx + 4, cy - 9, cx - 5, cy, clip, col, 3);
      DrawLineSeg(cx - 5, cy, cx + 4, cy + 9, clip, col, 3);
    } else {
      DrawLineSeg(cx - 4, cy - 9, cx + 5, cy, clip, col, 3);
      DrawLineSeg(cx + 5, cy, cx - 4, cy + 9, clip, col, 3);
    }
  }

  void DrawPowerIcon(lv_coord_t cx, lv_coord_t cy, const lv_area_t* clip, lv_color_t col) {
    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.color = col;
    dsc.width = 3;
    dsc.round_start = 1;
    dsc.round_end = 1;
    lv_draw_arc(cx, cy + 1, 10, 315, 225, clip, &dsc);
    DrawLineSeg(cx, cy - 11, cx, cy - 1, clip, col, 3);
  }

  void DrawSpeaker(lv_coord_t cx, lv_coord_t cy, uint8_t scale, const lv_area_t* clip, lv_color_t col) {
    // scale 2 = full icon, scale 1 = mini corner icon
    const lv_coord_t sx = static_cast<lv_coord_t>(cx - (scale == 2 ? 5 : 2));
    if (scale == 2) {
      DrawSolidRect(sx - 5, cy - 3, sx - 1, cy + 3, clip, col);
      for (lv_coord_t i = 0; i < 6; ++i) {
        DrawSolidRect(sx + i, cy - 3 - i, sx + i, cy + 3 + i, clip, col);
      }
    } else {
      DrawSolidRect(sx - 3, cy - 1, sx - 1, cy + 1, clip, col);
      for (lv_coord_t i = 0; i < 3; ++i) {
        DrawSolidRect(sx + i, cy - 1 - i, sx + i, cy + 1 + i, clip, col);
      }
    }
  }

  void DrawVolIcon(lv_coord_t cx, lv_coord_t cy, bool plus, const lv_area_t* clip, lv_color_t col) {
    DrawSpeaker(cx, cy, 2, clip, col);
    const lv_coord_t px = cx + 8;
    DrawLineSeg(px - 4, cy, px + 4, cy, clip, col, 2);
    if (plus) {
      DrawLineSeg(px, cy - 4, px, cy + 4, clip, col, 2);
    }
  }

  void DrawMuteIcon(lv_coord_t cx, lv_coord_t cy, uint8_t scale, const lv_area_t* clip, lv_color_t col) {
    DrawSpeaker(cx, cy, scale, clip, col);
    const lv_coord_t xx = static_cast<lv_coord_t>(cx + (scale == 2 ? 8 : 4));
    const lv_coord_t r = (scale == 2) ? 4 : 2;
    const lv_coord_t w = (scale == 2) ? 2 : 1;
    DrawLineSeg(xx - r, cy - r, xx + r, cy + r, clip, col, w);
    DrawLineSeg(xx - r, cy + r, xx + r, cy - r, clip, col, w);
  }

  void DrawBackIcon(lv_coord_t cx, lv_coord_t cy, const lv_area_t* clip, lv_color_t col) {
    DrawLineSeg(cx - 7, cy - 2, cx + 4, cy - 2, clip, col, 2);
    DrawLineSeg(cx + 4, cy + 7, cx - 4, cy + 7, clip, col, 2);
    lv_draw_line_dsc_t dsc;
    lv_draw_line_dsc_init(&dsc);
    dsc.color = col;
    dsc.width = 2;
    dsc.round_start = 1;
    dsc.round_end = 1;
    lv_draw_arc(cx + 4, cy + 2, 5, 270, 90, clip, &dsc);
    // Arrowhead pointing left at (cx - 8, cy - 2)
    DrawLineSeg(cx - 8, cy - 2, cx - 3, cy - 6, clip, col, 2);
    DrawLineSeg(cx - 8, cy - 2, cx - 3, cy + 2, clip, col, 2);
  }

  void DrawHomeIcon(lv_coord_t cx, lv_coord_t cy, uint8_t scale, const lv_area_t* clip, lv_color_t col) {
    if (scale == 2) {
      DrawLineSeg(cx - 10, cy, cx, cy - 9, clip, col, 2);
      DrawLineSeg(cx, cy - 9, cx + 10, cy, clip, col, 2);
      DrawLineSeg(cx - 7, cy - 1, cx - 7, cy + 8, clip, col, 2);
      DrawLineSeg(cx + 7, cy - 1, cx + 7, cy + 8, clip, col, 2);
      DrawLineSeg(cx - 7, cy + 8, cx + 7, cy + 8, clip, col, 2);
      DrawSolidRect(cx - 2, cy + 3, cx + 2, cy + 8, clip, col);
    } else {
      DrawLineSeg(cx - 5, cy, cx, cy - 4, clip, col, 1);
      DrawLineSeg(cx, cy - 4, cx + 5, cy, clip, col, 1);
      DrawLineSeg(cx - 3, cy, cx - 3, cy + 4, clip, col, 1);
      DrawLineSeg(cx + 3, cy, cx + 3, cy + 4, clip, col, 1);
      DrawLineSeg(cx - 3, cy + 4, cx + 3, cy + 4, clip, col, 1);
      DrawSolidRect(cx - 1, cy + 2, cx + 1, cy + 4, clip, col);
    }
  }

  void DrawBulbIcon(lv_coord_t cx, lv_coord_t cy, uint8_t scale, const lv_area_t* clip, lv_color_t col) {
    if (scale == 2) {
      const lv_area_t globe {static_cast<lv_coord_t>(cx - 8),
                             static_cast<lv_coord_t>(cy - 10),
                             static_cast<lv_coord_t>(cx + 8),
                             static_cast<lv_coord_t>(cy + 6)};
      DrawBox(globe, clip, col, false, col, LV_RADIUS_CIRCLE, 2);
      DrawSolidRect(cx - 4, cy + 6, cx + 4, cy + 8, clip, col, 1);
      DrawLineSeg(cx - 3, cy + 10, cx + 3, cy + 10, clip, col, 2);
      // Warm glow rays
      DrawLineSeg(cx, cy - 15, cx, cy - 13, clip, col, 2);
      DrawLineSeg(cx - 13, cy - 2, cx - 11, cy - 2, clip, col, 2);
      DrawLineSeg(cx + 11, cy - 2, cx + 13, cy - 2, clip, col, 2);
      DrawLineSeg(cx - 10, cy - 11, cx - 8, cy - 9, clip, col, 2);
      DrawLineSeg(cx + 8, cy - 9, cx + 10, cy - 11, clip, col, 2);
    } else {
      const lv_area_t globe {static_cast<lv_coord_t>(cx - 3),
                             static_cast<lv_coord_t>(cy - 5),
                             static_cast<lv_coord_t>(cx + 3),
                             static_cast<lv_coord_t>(cy + 1)};
      DrawBox(globe, clip, col, false, col, LV_RADIUS_CIRCLE, 1);
      DrawSolidRect(cx - 1, cy + 2, cx + 1, cy + 3, clip, col);
      DrawLineSeg(cx, cy - 7, cx, cy - 7, clip, col, 1);
      DrawLineSeg(cx - 5, cy - 2, cx - 5, cy - 2, clip, col, 1);
      DrawLineSeg(cx + 5, cy - 2, cx + 5, cy - 2, clip, col, 1);
    }
  }

  void DrawProgressBar(const lv_area_t& a, const lv_area_t* clip, uint16_t permille, lv_color_t track, lv_color_t fill) {
    const lv_coord_t x1 = static_cast<lv_coord_t>(a.x1 + 6);
    const lv_coord_t x2 = static_cast<lv_coord_t>(a.x2 - 6);
    const lv_coord_t y1 = static_cast<lv_coord_t>(a.y2 - 6);
    const lv_coord_t y2 = static_cast<lv_coord_t>(a.y2 - 3);
    DrawSolidRect(x1, y1, x2, y2, clip, track, 2);
    const lv_coord_t fw = static_cast<lv_coord_t>((static_cast<int32_t>(x2 - x1 + 1) * permille) / 1000);
    if (fw > 0) {
      DrawSolidRect(x1, y1, static_cast<lv_coord_t>(std::min<int32_t>(x2, x1 + fw - 1)), y2, clip, fill, 2);
    }
  }

  void DrawOkText(const lv_area_t& box, const lv_area_t* clip, lv_color_t col) {
    static constexpr const char* txt = "OK";
    const lv_font_t* font = &jetbrains_mono_bold_20;
    const lv_coord_t w = _lv_txt_get_width(txt, 2, font, 0, LV_TXT_FLAG_NONE);
    const lv_coord_t h = lv_font_get_line_height(font);
    const lv_area_t coords {
      static_cast<lv_coord_t>(box.x1 + (box.x2 - box.x1 + 1 - w) / 2),
      static_cast<lv_coord_t>(box.y1 + (box.y2 - box.y1 + 1 - h) / 2),
      239,
      239,
    };
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.color = col;
    dsc.opa = LV_OPA_COVER;
    dsc.flag = LV_TXT_FLAG_EXPAND;
    lv_draw_label(&coords, clip, &dsc, txt, nullptr);
  }

  lv_design_res_t RemoteDesignCb(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* screen = static_cast<HomeAssistantTvRemote*>(obj->user_data);
    if (screen != nullptr) {
      return screen->OnDesign(clipArea, mode);
    }
    return LV_DESIGN_RES_OK;
  }

  void RemoteEventCb(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<HomeAssistantTvRemote*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }
}

HomeAssistantTvRemote::HomeAssistantTvRemote(Controllers::HomeAssistantService& haService, Controllers::MotorController& motorController)
  : haService {haService}, motorController {motorController} {
  canvasObj = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_pos(canvasObj, 0, 0);
  lv_obj_set_size(canvasObj, 240, 240);
  lv_obj_set_click(canvasObj, true);
  lv_obj_set_drag(canvasObj, false);
  canvasObj->user_data = this;
  lv_obj_set_design_cb(canvasObj, RemoteDesignCb);
  lv_obj_set_event_cb(canvasObj, RemoteEventCb);
  lv_obj_invalidate(canvasObj);

  taskRefresh = lv_task_create(RefreshTaskCallback, 40, LV_TASK_PRIO_MID, this);
}

HomeAssistantTvRemote::~HomeAssistantTvRemote() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void HomeAssistantTvRemote::InvalidateCell(int8_t cell) {
  if (canvasObj == nullptr || cell < 0 || cell >= 9) {
    return;
  }
  const lv_area_t a = CellArea(cell);
  lv_obj_invalidate_area(canvasObj, &a);
}

void HomeAssistantTvRemote::Refresh() {
  if (pressedCell != 0 && pressedCell != 6 && pressedCell != 8) {
    return;
  }
  if (holdFired) {
    return;
  }
  const uint32_t elapsedMs = static_cast<uint32_t>(xTaskGetTickCount() - pressStartTick);
  if (elapsedMs < kMorphStartMs) {
    return;
  }

  morphShown = true;
  if (elapsedMs >= kHoldTriggerMs) {
    holdPermille = 1000;
    holdFired = true;
    motorController.RunUiHaptic(32);
    const TvButton cmd = (pressedCell == 0) ? TvButton::MovieScene : ((pressedCell == 6) ? TvButton::Mute : TvButton::Home);
    haService.SendTvCommand(cmd);
    InvalidateCell(pressedCell);
    return;
  }

  const uint16_t nextPermille = static_cast<uint16_t>(((elapsedMs - kMorphStartMs) * 1000u) / (kHoldTriggerMs - kMorphStartMs));
  if (nextPermille != holdPermille) {
    holdPermille = nextPermille;
    InvalidateCell(pressedCell);
  }
}

lv_design_res_t HomeAssistantTvRemote::OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode) {
  if (mode == LV_DESIGN_COVER_CHK) {
    return LV_DESIGN_RES_COVER;
  }
  if (mode != LV_DESIGN_DRAW_MAIN || clipArea == nullptr) {
    return LV_DESIGN_RES_OK;
  }

  DrawSolidRect(0, 0, 239, 239, clipArea, kBg);

  for (int8_t i = 0; i < 9; ++i) {
    const lv_area_t b = CellArea(i);
    if (b.x2 < clipArea->x1 || b.x1 > clipArea->x2 || b.y2 < clipArea->y1 || b.y1 > clipArea->y2) {
      continue;
    }
    const lv_coord_t cx = static_cast<lv_coord_t>((b.x1 + b.x2) / 2);
    const lv_coord_t cy = static_cast<lv_coord_t>((b.y1 + b.y2) / 2);
    const bool isPressed = (pressedCell == i);

    if (i == 2) {
      const lv_area_t ring {static_cast<lv_coord_t>(cx - 26),
                            static_cast<lv_coord_t>(cy - 26),
                            static_cast<lv_coord_t>(cx + 26),
                            static_cast<lv_coord_t>(cy + 26)};
      DrawBox(ring, clipArea, isPressed ? kMuteBg : kBg, isPressed, kPower, LV_RADIUS_CIRCLE, 2);
      DrawPowerIcon(cx, cy, clipArea, kPower);
    } else if (i == 4) {
      const lv_area_t ring {static_cast<lv_coord_t>(cx - 29),
                            static_cast<lv_coord_t>(cy - 29),
                            static_cast<lv_coord_t>(cx + 29),
                            static_cast<lv_coord_t>(cy + 29)};
      DrawBox(ring, clipArea, isPressed ? kCyanBg : kBg, isPressed, kCyan, LV_RADIUS_CIRCLE, 2);
      DrawOkText(b, clipArea, kWhite);
    } else if (i == 1 || i == 3 || i == 5 || i == 7) {
      DrawBox(b, clipArea, isPressed ? kPressFill : kBg, isPressed, isPressed ? kCyan : kBorderMid, 10, 1);
      const int8_t dir = (i == 1) ? 0 : ((i == 3) ? 1 : ((i == 5) ? 2 : 3));
      DrawChevron(cx, cy, dir, clipArea, kCyan);
    } else if (i == 0) {
      if (isPressed && morphShown) {
        DrawBox(b, clipArea, kAmberBg, true, kAmber, 10, 2);
        DrawProgressBar(b, clipArea, holdPermille, kAmberTrack, kAmber);
        DrawBulbIcon(cx, cy - 3, 2, clipArea, kAmberBright);
      } else {
        DrawBox(b, clipArea, isPressed ? kPressFill : kBg, isPressed, isPressed ? kWhite : kBorderDim, 10, 1);
        DrawVolIcon(cx, cy - 3, true, clipArea, kWhite);
        DrawBulbIcon(static_cast<lv_coord_t>(b.x1 + 14), static_cast<lv_coord_t>(b.y2 - 12), 1, clipArea, kMini);
      }
    } else if (i == 6) {
      if (isPressed && morphShown) {
        DrawBox(b, clipArea, kMuteBg, true, kMute, 10, 2);
        DrawProgressBar(b, clipArea, holdPermille, kMuteTrack, kMute);
        DrawMuteIcon(cx, cy - 3, 2, clipArea, kMuteBright);
      } else {
        DrawBox(b, clipArea, isPressed ? kPressFill : kBg, isPressed, isPressed ? kWhite : kBorderDim, 10, 1);
        DrawVolIcon(cx, cy - 3, false, clipArea, kWhite);
        DrawMuteIcon(static_cast<lv_coord_t>(b.x1 + 14), static_cast<lv_coord_t>(b.y2 - 12), 1, clipArea, kMini);
      }
    } else {
      if (isPressed && morphShown) {
        DrawBox(b, clipArea, kCyanBg, true, kCyan, 10, 2);
        DrawProgressBar(b, clipArea, holdPermille, kCyanTrack, kCyan);
        DrawHomeIcon(cx, cy - 3, 2, clipArea, kCyanBright);
      } else {
        DrawBox(b, clipArea, isPressed ? kPressFill : kBg, isPressed, isPressed ? kWhite : kBorderBack, 10, 1);
        DrawBackIcon(cx, cy - 4, clipArea, kWhite);
        DrawHomeIcon(static_cast<lv_coord_t>(b.x2 - 14), static_cast<lv_coord_t>(b.y2 - 12), 1, clipArea, kMini);
      }
    }
  }
  return LV_DESIGN_RES_OK;
}

void HomeAssistantTvRemote::OnEvent(lv_obj_t*, lv_event_t event) {
  if (event == LV_EVENT_PRESSED) {
    lv_indev_t* indev = lv_indev_get_act();
    if (indev == nullptr) {
      return;
    }
    lv_point_t pt {};
    lv_indev_get_point(indev, &pt);
    const int8_t cell = HitTestCell(pt.x, pt.y);
    if (cell >= 0) {
      pressedCell = cell;
      morphShown = false;
      holdFired = false;
      holdPermille = 0;
      pressStartTick = xTaskGetTickCount();
      InvalidateCell(cell);
    }
  } else if (event == LV_EVENT_RELEASED) {
    if (pressedCell >= 0) {
      const int8_t cell = pressedCell;
      const bool alreadyFired = holdFired;
      pressedCell = -1;
      morphShown = false;
      holdFired = false;
      holdPermille = 0;
      InvalidateCell(cell);
      if (!alreadyFired) {
        motorController.RunUiHaptic(cell == 2 ? 20 : 10);
        haService.SendTvCommand(kCellToButton[cell]);
      }
    }
  } else if (event == LV_EVENT_PRESS_LOST) {
    if (pressedCell >= 0) {
      const int8_t cell = pressedCell;
      pressedCell = -1;
      morphShown = false;
      holdFired = false;
      holdPermille = 0;
      InvalidateCell(cell);
    }
  }
}
