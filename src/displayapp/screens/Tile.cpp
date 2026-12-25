#include "displayapp/screens/Tile.h"
#include "displayapp/screens/BentoUi.h"
#include "components/ble/BleController.h"

using namespace Pinetime::Applications::Screens;

namespace {
  void TileBtnEventCb(lv_obj_t* obj, lv_event_t event) {
    if (event != LV_EVENT_SHORT_CLICKED) {
      return;
    }
    auto* screen = static_cast<Tile*>(lv_obj_get_user_data(obj));
    if (screen != nullptr) {
      screen->OnButtonEvent(obj);
    }
  }

  lv_design_res_t PacIconDesignCb(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    if (mode != LV_DESIGN_DRAW_MAIN) {
      return LV_DESIGN_RES_OK;
    }
    const lv_coord_t cx = static_cast<lv_coord_t>((obj->coords.x1 + obj->coords.x2) / 2);
    const lv_coord_t cy = static_cast<lv_coord_t>((obj->coords.y1 + obj->coords.y2) / 2);
    constexpr lv_coord_t r = 9; // matches 20px white FontAwesome icons

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = LV_COLOR_WHITE;
    dsc.bg_opa = LV_OPA_COVER;
    dsc.radius = LV_RADIUS_CIRCLE;
    const lv_area_t body {static_cast<lv_coord_t>(cx - r),
                          static_cast<lv_coord_t>(cy - r),
                          static_cast<lv_coord_t>(cx + r),
                          static_cast<lv_coord_t>(cy + r)};
    lv_draw_rect(&body, clipArea, &dsc);

    // Mouth wedge (matches Bento tile surface)
    dsc.bg_color = BentoUi::kSurface;
    dsc.radius = 0;
    const lv_point_t mouth[3] = {
      {cx, cy},
      {static_cast<lv_coord_t>(cx + r + 2), static_cast<lv_coord_t>(cy - 6)},
      {static_cast<lv_coord_t>(cx + r + 2), static_cast<lv_coord_t>(cy + 6)},
    };
    lv_draw_triangle(mouth, clipArea, &dsc);

    // Eye
    dsc.radius = LV_RADIUS_CIRCLE;
    const lv_area_t eye {static_cast<lv_coord_t>(cx - 1),
                         static_cast<lv_coord_t>(cy - 6),
                         static_cast<lv_coord_t>(cx + 2),
                         static_cast<lv_coord_t>(cy - 3)};
    lv_draw_rect(&eye, clipArea, &dsc);
    return LV_DESIGN_RES_OK;
  }

  lv_design_res_t DinoIconDesignCb(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    if (mode != LV_DESIGN_DRAW_MAIN) {
      return LV_DESIGN_RES_OK;
    }
    static constexpr uint16_t kIconRows[12] = {
      0x3E, 0x7F, 0x6F, 0x7F, 0x7C, 0x7F, 0x8F4, 0xDF8, 0xFF0, 0x7E0, 0x3C0, 0x360,
    };
    const lv_coord_t ox = static_cast<lv_coord_t>((obj->coords.x1 + obj->coords.x2) / 2 - 12);
    const lv_coord_t oy = static_cast<lv_coord_t>((obj->coords.y1 + obj->coords.y2) / 2 - 12);

    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_color = LV_COLOR_WHITE;
    dsc.bg_opa = LV_OPA_COVER;
    for (int r = 0; r < 12; ++r) {
      for (int c = 0; c < 12; ++c) {
        if ((kIconRows[r] & (1U << (11 - c))) != 0U) {
          const lv_area_t px {static_cast<lv_coord_t>(ox + c * 2),
                              static_cast<lv_coord_t>(oy + r * 2),
                              static_cast<lv_coord_t>(ox + c * 2 + 1),
                              static_cast<lv_coord_t>(oy + r * 2 + 1)};
          lv_draw_rect(&px, clipArea, &dsc);
        }
      }
    }
    return LV_DESIGN_RES_OK;
  }
}

Tile::Tile(uint8_t screenID,
           uint8_t numScreens,
           DisplayApp* app,
           Controllers::Settings& settingsController,
           const Controllers::Battery& batteryController,
           const Controllers::Ble& bleController,
           const Controllers::AlarmController& alarmController,
           Controllers::DateTime& dateTimeController,
           std::array<Applications, 6>& applications)
  : app {app},
    dateTimeController {dateTimeController},
    pageIndicator(screenID, numScreens),
    statusIcons(batteryController, bleController, alarmController) {

  settingsController.SetAppMenu(screenID);
  BentoUi::SetScreenBg();

  statusIcons.Create();
  lv_obj_align(statusIcons.GetObject(), lv_scr_act(), LV_ALIGN_IN_TOP_RIGHT, -8, 2);

  label_time = BentoUi::MakeLabel(lv_scr_act(), "", BentoUi::kMuted, &jetbrains_mono_14, false);
  lv_obj_align(label_time, nullptr, LV_ALIGN_IN_TOP_LEFT, 8, 5);

  pageIndicator.Create();

  constexpr lv_coord_t kTileW = 69;
  constexpr lv_coord_t kTileH = 86;
  constexpr lv_coord_t kGap = 8;
  constexpr lv_coord_t kStartX = 8;
  constexpr lv_coord_t kStartY = 38;

  for (uint8_t i = 0; i < 6; i++) {
    apps[i] = applications[i].application;
    const lv_coord_t x = static_cast<lv_coord_t>(kStartX + (i % 3) * (kTileW + kGap));
    const lv_coord_t y = static_cast<lv_coord_t>(kStartY + (i / 3) * (kTileH + kGap));
    const bool valid = (applications[i].application != Apps::None && applications[i].enabled);
    const lv_color_t bg = valid ? BentoUi::kSurface : BentoUi::kBarBg;
    const lv_color_t border = valid ? BentoUi::kBorder : BentoUi::kBarBorder;

    if (valid) {
      if (applications[i].application == Apps::PacRing || applications[i].application == Apps::Dino) {
        tileBtns[i] = BentoUi::MakeButton(lv_scr_act(), x, y, kTileW, kTileH, 16, bg, border, 1, this, TileBtnEventCb);
        lv_obj_t* ico = lv_obj_create(tileBtns[i], nullptr);
        lv_obj_set_size(ico, 32, 32);
        lv_obj_align(ico, tileBtns[i], LV_ALIGN_CENTER, 0, 0);
        lv_obj_set_click(ico, false);
        lv_obj_set_design_cb(ico, (applications[i].application == Apps::PacRing) ? PacIconDesignCb : DinoIconDesignCb);
      } else {
        tileBtns[i] = BentoUi::MakeLabeledButton(
          lv_scr_act(), x, y, kTileW, kTileH, 16, bg, border, 1, applications[i].icon, LV_COLOR_WHITE, &jetbrains_mono_bold_20, this, TileBtnEventCb);
      }
    } else {
      tileBtns[i] = BentoUi::MakeCard(lv_scr_act(), x, y, kTileW, kTileH, 16, bg, border, 1);
      if (applications[i].application != Apps::None && applications[i].icon != nullptr) {
        lv_obj_t* lbl = BentoUi::MakeLabel(tileBtns[i], applications[i].icon, BentoUi::kDotOff, &jetbrains_mono_bold_20);
        lv_obj_align(lbl, tileBtns[i], LV_ALIGN_CENTER, 0, 0);
      }
    }
  }

  Refresh();
  taskRefresh = lv_task_create(RefreshTaskCallback, 250, LV_TASK_PRIO_MID, this);
}

Tile::~Tile() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void Tile::Refresh() {
  statusIcons.Update();
  currentDateTime = std::chrono::time_point_cast<std::chrono::minutes>(dateTimeController.CurrentDateTime());
  if (currentDateTime.IsUpdated()) {
    lv_label_set_text(label_time, dateTimeController.FormattedTime().c_str());
  }
}

void Tile::OnButtonEvent(lv_obj_t* obj) {
  for (uint8_t i = 0; i < 6; i++) {
    if (obj == tileBtns[i] && apps[i] != Apps::None) {
      app->PlayUiHaptic(12);
      app->StartApp(apps[i], DisplayApp::FullRefreshDirections::Up);
      running = false;
      return;
    }
  }
}
