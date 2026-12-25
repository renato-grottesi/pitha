#include "displayapp/screens/List.h"
#include "displayapp/DisplayApp.h"
#include "displayapp/screens/Symbols.h"
#include "displayapp/screens/BentoUi.h"

using namespace Pinetime::Applications::Screens;

namespace {
  void ButtonEventHandler(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<List*>(obj->user_data);
    screen->OnButtonEvent(obj, event);
  }
}

List::List(uint8_t screenID,
           uint8_t numScreens,
           DisplayApp* app,
           Controllers::Settings& settingsController,
           std::array<Applications, MAXLISTITEMS>& applications,
           const std::array<const char*, MAXLISTITEMS>& subtitles)
  : app {app}, settingsController {settingsController}, pageIndicator(screenID, numScreens) {

  BentoUi::SetScreenBg();

  settingsController.SetSettingsMenu(screenID);

  pageIndicator.Create();

  lv_obj_t* container = lv_cont_create(lv_scr_act(), nullptr);

  lv_obj_set_style_local_bg_opa(container, LV_CONT_PART_MAIN, LV_STATE_DEFAULT, LV_OPA_TRANSP);
  static constexpr int innerPad = 4;
  lv_obj_set_style_local_pad_inner(container, LV_CONT_PART_MAIN, LV_STATE_DEFAULT, innerPad);
  lv_obj_set_style_local_border_width(container, LV_CONT_PART_MAIN, LV_STATE_DEFAULT, 0);

  lv_obj_set_pos(container, 0, 0);
  lv_obj_set_width(container, LV_HOR_RES - 8);
  lv_obj_set_height(container, LV_VER_RES);
  lv_cont_set_layout(container, LV_LAYOUT_COLUMN_LEFT);

  for (int i = 0; i < MAXLISTITEMS; i++) {
    apps[i] = applications[i].application;
    if (applications[i].application != Apps::None) {

      static constexpr int btnHeight = (LV_HOR_RES_MAX - ((MAXLISTITEMS - 1) * innerPad)) / MAXLISTITEMS;
      itemApps[i] = lv_btn_create(container, nullptr);
      BentoUi::StyleButton(itemApps[i], BentoUi::kSurface, BentoUi::kBorder, 1, 12);
      lv_obj_set_width(itemApps[i], LV_HOR_RES - 10);
      lv_obj_set_height(itemApps[i], btnHeight);
      lv_obj_set_event_cb(itemApps[i], ButtonEventHandler);
      lv_btn_set_layout(itemApps[i], LV_LAYOUT_OFF);
      itemApps[i]->user_data = this;
      lv_obj_set_style_local_clip_corner(itemApps[i], LV_BTN_PART_MAIN, LV_STATE_DEFAULT, true);

      lv_obj_t* iconBox = BentoUi::MakeCard(itemApps[i], 8, 9, 38, btnHeight - 18, 9, BentoUi::kBarBg, BentoUi::kBarBorder, 1);
      lv_obj_t* icon = BentoUi::MakeLabel(iconBox, applications[i].icon, BentoUi::kAmber, &jetbrains_mono_bold_20, true);
      lv_obj_align(icon, iconBox, LV_ALIGN_CENTER, 0, 0);

      const bool hasSub = (subtitles[i] != nullptr && subtitles[i][0] != '\0');
      lv_obj_t* text = BentoUi::MakeLabel(itemApps[i], applications[i].name, LV_COLOR_WHITE, &jetbrains_mono_bold_20, false);
      if (hasSub) {
        lv_obj_set_pos(text, 54, 7);
        lv_obj_t* sub = BentoUi::MakeLabel(itemApps[i], subtitles[i], BentoUi::kMuted, &jetbrains_mono_14, false);
        lv_obj_set_pos(sub, 54, 32);
      } else {
        lv_obj_align(text, iconBox, LV_ALIGN_OUT_RIGHT_MID, 10, 0);
      }

      lv_obj_t* chev = BentoUi::MakeLabel(itemApps[i], ">", BentoUi::kDotOff, &jetbrains_mono_14, true);
      lv_obj_align(chev, itemApps[i], LV_ALIGN_IN_RIGHT_MID, -10, 0);
    }
  }
}

List::~List() {
  lv_obj_clean(lv_scr_act());
}

void List::OnButtonEvent(lv_obj_t* object, lv_event_t event) {
  if (event == LV_EVENT_CLICKED) {
    for (int i = 0; i < MAXLISTITEMS; i++) {
      if (apps[i] != Apps::None && object == itemApps[i]) {
        app->PlayUiHaptic(12);
        app->StartApp(apps[i], DisplayApp::FullRefreshDirections::Up);
        running = false;
        return;
      }
    }
  }
}
