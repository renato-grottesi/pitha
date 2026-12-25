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
      tileBtns[i] = BentoUi::MakeLabeledButton(
        lv_scr_act(), x, y, kTileW, kTileH, 16, bg, border, 1, applications[i].icon, LV_COLOR_WHITE, &jetbrains_mono_bold_20, this, TileBtnEventCb);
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
