#include "displayapp/screens/Tamagotchi.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <task.h>

#include "components/battery/BatteryController.h"
#include "components/ble/HomeAssistantService.h"
#include "components/ble/NotificationManager.h"
#include "components/ble/SimpleWeatherService.h"
#include "components/calendar/CalendarController.h"
#include "components/datetime/DateTimeController.h"
#include "components/fs/FS.h"
#include "components/lucid/LucidController.h"
#include "components/motor/MotorController.h"
#include "components/settings/Settings.h"
#include "displayapp/screens/BentoUi.h"
#include "systemtask/SystemTask.h"

using namespace Pinetime::Applications::Screens;
using Pinetime::Controllers::PetController;

namespace {
  void UiEventCb(lv_obj_t* obj, lv_event_t event) {
    if (event != LV_EVENT_SHORT_CLICKED) {
      return;
    }
    auto* scr = static_cast<Tamagotchi*>(lv_obj_get_user_data(obj));
    if (scr != nullptr) {
      scr->OnUiEvent(obj, event);
    }
  }

  lv_design_res_t CanvasDesignCb(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    if (mode != LV_DESIGN_DRAW_MAIN) {
      return LV_DESIGN_RES_OK;
    }
    auto* scr = static_cast<Tamagotchi*>(lv_obj_get_user_data(obj));
    if (scr != nullptr) {
      scr->DrawCanvas(obj, clipArea);
    }
    return LV_DESIGN_RES_OK;
  }

  // Built-in 2-bit 28x24 Spotted Yoshi Egg fallback in ROM (168 bytes: 24 rows x 7 bytes, 2bpp MSB-first).
  // Palette: 0 = transparent, 1 = dark outline (0x10,0x16,0x1F), 2 = green spots, 3 = white shell.
  constexpr uint8_t kRomEgg28[24][7] = {
    {0x00, 0x00, 0x05, 0x55, 0x50, 0x00, 0x00},
    {0x00, 0x00, 0x5F, 0xFF, 0xF5, 0x00, 0x00},
    {0x00, 0x01, 0xFA, 0xAF, 0xFF, 0x50, 0x00},
    {0x00, 0x07, 0xEA, 0xAB, 0xFF, 0xF4, 0x00},
    {0x00, 0x1F, 0xEA, 0xAB, 0xFF, 0xFD, 0x00},
    {0x00, 0x7F, 0xFA, 0xAF, 0xFF, 0xFF, 0x40},
    {0x00, 0x7F, 0xFF, 0xFF, 0xFF, 0xAB, 0x40},
    {0x01, 0xFF, 0xFF, 0xFF, 0xFE, 0xAA, 0xD0},
    {0x01, 0xFF, 0xFF, 0xFF, 0xFE, 0xAA, 0xB4},
    {0x07, 0xFF, 0xFF, 0xFF, 0xFE, 0xAA, 0xB4},
    {0x07, 0xFA, 0xAF, 0xFF, 0xFF, 0xAA, 0xF4},
    {0x07, 0xEA, 0xAB, 0xFF, 0xFF, 0xFF, 0xF4},
    {0x07, 0xAA, 0xAA, 0xFF, 0xFF, 0xFF, 0xF4},
    {0x07, 0xAA, 0xAA, 0xFF, 0xFF, 0xFF, 0xF4},
    {0x07, 0xEA, 0xAB, 0xFF, 0xFF, 0xFF, 0xF4},
    {0x07, 0xFA, 0xAF, 0xFF, 0xFA, 0xBF, 0xF4},
    {0x01, 0xFF, 0xFF, 0xFF, 0xEA, 0xAF, 0xD0},
    {0x01, 0xFF, 0xFF, 0xFF, 0xEA, 0xAF, 0xD0},
    {0x00, 0x7F, 0xFF, 0xFF, 0xFA, 0xBF, 0x40},
    {0x00, 0x1F, 0xFF, 0xFF, 0xFF, 0xFD, 0x00},
    {0x00, 0x05, 0xFF, 0xFF, 0xFF, 0xD4, 0x00},
    {0x00, 0x00, 0x5F, 0xFF, 0xFD, 0x40, 0x00},
    {0x00, 0x00, 0x05, 0x55, 0x54, 0x00, 0x00},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
  };

  inline void DrawPxRect(lv_coord_t x1,
                         lv_coord_t y1,
                         lv_coord_t w,
                         lv_coord_t h,
                         lv_color_t col,
                         const lv_area_t* clipArea,
                         lv_draw_rect_dsc_t& dsc) {
    dsc.bg_color = col;
    const lv_area_t a {x1, y1, static_cast<lv_coord_t>(x1 + w - 1), static_cast<lv_coord_t>(y1 + h - 1)};
    lv_draw_rect(&a, clipArea, &dsc);
  }
}

Tamagotchi::Tamagotchi(PetController& petController,
                       Controllers::DateTime& dateTimeController,
                       const Controllers::Battery& batteryController,
                       Controllers::Settings& settingsController,
                       Controllers::NotificationManager& notificationManager,
                       Controllers::MotorController& motorController,
                       Controllers::FS& fs,
                       Controllers::LucidController* lucidController,
                       Controllers::SimpleWeatherService* weatherService,
                       Controllers::HomeAssistantService* haService,
                       System::SystemTask* systemTask)
  : petController {petController},
    dateTimeController {dateTimeController},
    batteryController {batteryController},
    settingsController {settingsController},
    notificationManager {notificationManager},
    motorController {motorController},
    fs {fs},
    lucidController {lucidController},
    weatherService {weatherService},
    haService {haService},
    systemTask {systemTask} {

  CheckResourcePack();
  renderedStage = petController.GetStage();
  view = (renderedStage == PetController::Stage::Dead) ? View::Memorial : View::Habitat;
  BuildCurrentView();

  taskRefresh = lv_task_create(RefreshTaskCallback, 500, LV_TASK_PRIO_MID, this);
}

Tamagotchi::~Tamagotchi() {
  if (taskRefresh != nullptr) {
    lv_task_del(taskRefresh);
  }
  lv_obj_clean(lv_scr_act());
}

uint32_t Tamagotchi::CurrentUnix() const {
  const std::time_t t = std::chrono::system_clock::to_time_t(
    std::chrono::time_point_cast<std::chrono::system_clock::duration>(dateTimeController.CurrentDateTime()));
  return (t > 0) ? static_cast<uint32_t>(t) : 0u;
}

bool Tamagotchi::HasIndoorTemp(int16_t& outTempX10) const {
  if (haService == nullptr || !haService->IsBleConnected()) {
    return false;
  }
  if (haService->HasThermostatCurrent()) {
    outTempX10 = haService->GetThermostatCurrentX10();
    return true;
  }
  for (uint8_t i = 0u; i < Controllers::HomeAssistantService::NumTemps; ++i) {
    const auto& s = haService->GetTempSensor(i);
    if (s.valid && !Controllers::HomeAssistantService::IsSlotHidden(s.name)) {
      outTempX10 = s.tempX10;
      return true;
    }
  }
  return false;
}

void Tamagotchi::CheckResourcePack() {
  resChecked = true;
  resValid = false;
  loadedSpriteIdx = 0xFFu;
  loadedPaletteIdx = 0xFFu;

  lfs_file_t file {};
  if (fs.FileOpen(&file, kResPath, LFS_O_RDONLY) != LFS_ERR_OK) {
    return;
  }

  ResHeader hdr {};
  if (fs.FileRead(&file, reinterpret_cast<uint8_t*>(&hdr), sizeof(hdr)) != static_cast<int>(sizeof(hdr)) ||
      hdr.magic != kResMagic || hdr.version != kResVersion || hdr.paletteCount != kPaletteCount ||
      hdr.spriteCount != kTotalSprites) {
    fs.FileClose(&file);
    return;
  }

  const uint32_t payloadBytes =
    static_cast<uint32_t>(kPaletteCount) * 48u + static_cast<uint32_t>(kTotalSprites) * kSpriteBytes;
  uint32_t crc = 0u;
  uint8_t chunk[128];
  uint32_t rem = payloadBytes;
  bool ok = true;
  while (rem > 0u) {
    const uint32_t toRead = std::min<uint32_t>(rem, sizeof(chunk));
    if (fs.FileRead(&file, chunk, toRead) != static_cast<int>(toRead)) {
      ok = false;
      break;
    }
    crc = Controllers::CalendarController::Crc32Update(crc, chunk, toRead);
    rem -= toRead;
  }
  fs.FileClose(&file);

  if (ok && crc == hdr.payloadCrc32) {
    resValid = true;
  }
}

bool Tamagotchi::LoadSprite(uint8_t paletteIdx, uint8_t spriteIdx) {
  if (!resValid || paletteIdx >= kPaletteCount || spriteIdx >= kTotalSprites) {
    return false;
  }
  if (loadedPaletteIdx == paletteIdx && loadedSpriteIdx == spriteIdx) {
    return true;
  }

  lfs_file_t file {};
  if (fs.FileOpen(&file, kResPath, LFS_O_RDONLY) != LFS_ERR_OK) {
    return false;
  }

  if (loadedPaletteIdx != paletteIdx) {
    uint8_t rawPal[48];
    const uint32_t palOff = static_cast<uint32_t>(sizeof(ResHeader)) + static_cast<uint32_t>(paletteIdx) * 48u;
    if (fs.FileSeek(&file, palOff) < 0 || fs.FileRead(&file, rawPal, sizeof(rawPal)) != static_cast<int>(sizeof(rawPal))) {
      fs.FileClose(&file);
      return false;
    }
    for (uint8_t i = 0u; i < 16u; ++i) {
      activePalette[i] = LV_COLOR_MAKE(rawPal[i * 3u], rawPal[i * 3u + 1u], rawPal[i * 3u + 2u]);
    }
    loadedPaletteIdx = paletteIdx;
  }

  const uint32_t sprOff = static_cast<uint32_t>(sizeof(ResHeader)) + static_cast<uint32_t>(kPaletteCount) * 48u +
                          static_cast<uint32_t>(spriteIdx) * kSpriteBytes;
  if (fs.FileSeek(&file, sprOff) < 0 ||
      fs.FileRead(&file, activePixels, kSpriteBytes) != static_cast<int>(kSpriteBytes)) {
    fs.FileClose(&file);
    return false;
  }
  fs.FileClose(&file);
  loadedSpriteIdx = spriteIdx;
  return true;
}

void Tamagotchi::SwitchView(View next) {
  view = next;
  BuildCurrentView();
}

void Tamagotchi::BuildCurrentView() {
  lv_obj_clean(lv_scr_act());
  BentoUi::SetScreenBg();

  btnBack = nullptr;
  lblTitle = nullptr;
  pillTag = nullptr;
  lblTag = nullptr;
  cardStage = nullptr;
  spriteCanvas = nullptr;
  for (auto& p : pipFills) {
    p = nullptr;
  }
  pillMood = nullptr;
  lblMood = nullptr;
  lblSubMood = nullptr;
  btnPrimary = nullptr;
  btnSecondary = nullptr;
  for (auto& f : statFills) {
    f = nullptr;
  }
  for (auto& v : statVals) {
    v = nullptr;
  }
  lblFooter = nullptr;

  lv_obj_t* scr = lv_scr_act();
  renderedStage = petController.GetStage();
  const auto& sv = petController.GetSave();

  // Shared top bar {4, 3, 232, 29}
  lv_obj_t* topBar = BentoUi::MakeCard(scr, 4, 3, 232, 29, 8, BentoUi::kBarBg, BentoUi::kBarBorder, 1);

  if (view == View::Stats || view == View::History) {
    btnBack = BentoUi::MakeButton(scr, 4, 3, 126, 29, 8, BentoUi::kBarBg, BentoUi::kBarBorder, 0, this, UiEventCb);
    lblTitle = BentoUi::MakeLabel(btnBack, (view == View::Stats) ? "< STATS" : "< HISTORY", BentoUi::kCyan, &jetbrains_mono_14, true);
    lv_obj_align(lblTitle, btnBack, LV_ALIGN_IN_LEFT_MID, 7, 0);
  } else {
    lblTitle = BentoUi::MakeLabel(topBar, "", BentoUi::kCyan, &jetbrains_mono_14, false);
    lv_obj_align(lblTitle, topBar, LV_ALIGN_IN_LEFT_MID, 7, 0);
  }

  pillTag = BentoUi::MakeCard(topBar, 148, 3, 80, 21, 6, BentoUi::kSurface2, BentoUi::kCyan, 1);
  lblTag = BentoUi::MakeLabel(pillTag, "", BentoUi::kCyan, &jetbrains_mono_14, false);
  lv_obj_align(lblTag, pillTag, LV_ALIGN_CENTER, 0, 0);

  if (view == View::Habitat || view == View::Memorial) {
    cardStage = BentoUi::MakeCard(scr, 4, 35, 232, 157, 10, BentoUi::kSurface, BentoUi::kBorder, 1);

    spriteCanvas = lv_obj_create(cardStage, nullptr);
    lv_obj_set_size(spriteCanvas, 224, 110);
    lv_obj_set_pos(spriteCanvas, 4, 2);
    lv_obj_set_click(spriteCanvas, false);
    lv_obj_set_user_data(spriteCanvas, this);
    lv_obj_set_design_cb(spriteCanvas, CanvasDesignCb);

    if (view == View::Memorial) {
      lv_label_set_text_fmt(lblTitle, "%s RIP", PetController::SpeciesName(petController.GetSpecies()));
      lv_obj_set_style_local_text_color(lblTitle, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kMuted);
      BentoUi::StyleCard(pillTag, BentoUi::kIndigoBg, BentoUi::kIndigo, 1, 6);
      lv_obj_set_style_local_text_color(lblTag, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kIndigo);
      lv_label_set_text_fmt(lblTag, "AGE %uD", static_cast<unsigned>(sv.finalAgeDays));
      lv_obj_align(lblTag, pillTag, LV_ALIGN_CENTER, 0, 0);

      pillMood = BentoUi::MakeCard(cardStage, 8, 109, 216, 42, 7, BentoUi::kBarBg, BentoUi::kBarBorder, 1);
      lblMood = BentoUi::MakeLabel(pillMood, "", LV_COLOR_WHITE, &jetbrains_mono_14, false);
      const auto cause = petController.GetDeathCause();
      if (cause == PetController::DeathCause::OldAge) {
        lv_label_set_text_fmt(lblMood, "Old age (%ud)", static_cast<unsigned>(sv.finalAgeDays));
      } else {
        lv_label_set_text_fmt(lblMood, "%s (%ud)", PetController::CauseText(cause), static_cast<unsigned>(sv.finalAgeDays));
      }
      lv_obj_align(lblMood, pillMood, LV_ALIGN_IN_TOP_MID, 0, 4);

      lblSubMood = BentoUi::MakeLabel(pillMood, "", BentoUi::kMuted, &jetbrains_mono_14, false);
      lv_label_set_text_fmt(lblSubMood,
                            "Gen #%u | Best %ud",
                            static_cast<unsigned>(sv.generation),
                            static_cast<unsigned>(sv.bestAgeDays));
      lv_obj_align(lblSubMood, pillMood, LV_ALIGN_IN_BOTTOM_MID, 0, -3);

      btnPrimary = BentoUi::MakeLabeledButton(
        scr, 4, 196, 148, 41, 10, BentoUi::kGreenBg, BentoUi::kGreen, 1, "NEW EGG", BentoUi::kGreen, &jetbrains_mono_14, this, UiEventCb);
      btnSecondary = BentoUi::MakeLabeledButton(
        scr, 158, 196, 78, 41, 10, BentoUi::kSurface2, BentoUi::kBorder, 1, "HIST", BentoUi::kMuted, &jetbrains_mono_14, this, UiEventCb);
    } else if (renderedStage == PetController::Stage::Egg) {
      lv_label_set_text_fmt(lblTitle, "GEN #%u EGG", static_cast<unsigned>(sv.generation));
      lv_obj_set_style_local_text_color(lblTitle, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kGreen);
      BentoUi::StyleCard(pillTag, BentoUi::kGreenBg, BentoUi::kGreen, 1, 6);
      lv_obj_set_style_local_text_color(lblTag, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kGreen);
      lv_label_set_text(lblTag, "DAY 0");
      lv_obj_align(lblTag, pillTag, LV_ALIGN_CENTER, 0, 0);

      pillMood = BentoUi::MakeCard(cardStage, 8, 117, 216, 30, 7, BentoUi::kBarBg, BentoUi::kBarBorder, 1);
      lblMood = BentoUi::MakeLabel(pillMood, "", BentoUi::kGreen, &jetbrains_mono_14, false);
      if (sv.generation > 1u) {
        lv_label_set_text_fmt(lblMood, "Wobbling! Dex %u/6", static_cast<unsigned>(petController.CountSpeciesRaised()));
      } else {
        lv_label_set_text(lblMood, "Wobbling... 1 of 6!");
      }
      lv_obj_align(lblMood, pillMood, LV_ALIGN_CENTER, 0, 0);

      btnPrimary = BentoUi::MakeLabeledButton(
        scr, 4, 196, 232, 41, 10, BentoUi::kGreenBg, BentoUi::kGreen, 1, "HATCH EGG", BentoUi::kGreen, &jetbrains_mono_14, this, UiEventCb);
    } else {
      // Alive Habitat: 5 mini stat pips + mood pill + FEED / STATS
      for (uint8_t i = 0u; i < 5u; ++i) {
        const lv_coord_t px = static_cast<lv_coord_t>(12 + i * 43);
        lv_obj_t* track = BentoUi::MakeCard(cardStage, px, 110, 38, 7, 3, BentoUi::kBarBg, BentoUi::kBarBg, 0);
        pipFills[i] = BentoUi::MakeCard(track, 0, 0, 20, 7, 3, BentoUi::kGreen, BentoUi::kGreen, 0);
      }

      pillMood = BentoUi::MakeCard(cardStage, 8, 122, 216, 27, 7, BentoUi::kBarBg, BentoUi::kBarBorder, 1);
      lblMood = BentoUi::MakeLabel(pillMood, "", BentoUi::kGreen, &jetbrains_mono_14, false);
      lv_obj_align(lblMood, pillMood, LV_ALIGN_CENTER, 0, 0);

      btnPrimary = BentoUi::MakeLabeledButton(
        scr, 4, 196, 113, 41, 10, BentoUi::kGreenBg, BentoUi::kGreen, 1, "FEED", BentoUi::kGreen, &jetbrains_mono_14, this, UiEventCb);
      btnSecondary = BentoUi::MakeLabeledButton(
        scr, 123, 196, 113, 41, 10, BentoUi::kCyanBg, BentoUi::kCyan, 1, "STATS", BentoUi::kCyan, &jetbrains_mono_14, this, UiEventCb);

      RefreshHabitat();
    }
  } else if (view == View::Stats) {
    static constexpr const char* kNames[5] = {"FOOD", "FUN", "FIT", "REST", "STRESS"};
    for (uint8_t i = 0u; i < 5u; ++i) {
      const lv_coord_t y = static_cast<lv_coord_t>(36 + i * 33);
      lv_obj_t* row = BentoUi::MakeCard(scr, 4, y, 232, 29, 7, BentoUi::kSurface, BentoUi::kBarBorder, 1);
      lv_obj_t* nm = BentoUi::MakeLabel(row, kNames[i], (i == 4u) ? BentoUi::kMuted : LV_COLOR_WHITE, &jetbrains_mono_14, true);
      lv_obj_align(nm, row, LV_ALIGN_IN_LEFT_MID, 6, 0);

      lv_obj_t* trk = BentoUi::MakeCard(row, 70, 8, 114, 13, 5, BentoUi::kBarBg, BentoUi::kBorder, 1);
      statFills[i] = BentoUi::MakeCard(trk, 0, 0, 10, 13, 5, BentoUi::kGreen, BentoUi::kGreen, 0);

      statVals[i] = BentoUi::MakeLabel(row, "", BentoUi::kGreen, &jetbrains_mono_14, false);
      lv_obj_align(statVals[i], row, LV_ALIGN_IN_RIGHT_MID, -6, 0);
    }

    lv_obj_t* foot = BentoUi::MakeCard(scr, 4, 203, 232, 34, 8, BentoUi::kBarBg, BentoUi::kBorder, 1);
    lblFooter = BentoUi::MakeLabel(foot, "", BentoUi::kMuted, &jetbrains_mono_14, false);
    lv_obj_align(lblFooter, foot, LV_ALIGN_CENTER, 0, 0);

    RefreshStats();
  } else if (view == View::History) {
    BentoUi::StyleCard(pillTag, BentoUi::kCyanBg, BentoUi::kCyan, 1, 6);
    lv_obj_set_style_local_text_color(lblTag, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, BentoUi::kCyan);
    lv_label_set_text_fmt(lblTag, "DEX %u/6", static_cast<unsigned>(petController.CountSpeciesRaised()));
    lv_obj_align(lblTag, pillTag, LV_ALIGN_CENTER, 0, 0);

    const uint8_t cnt = std::min<uint8_t>(sv.histCount, PetController::kHistoryCap);
    if (cnt == 0u) {
      lv_obj_t* card = BentoUi::MakeCard(scr, 4, 38, 232, 158, 10, BentoUi::kSurface, BentoUi::kBorder, 1);
      lv_obj_t* lbl = BentoUi::MakeLabel(card, "No memorials yet", BentoUi::kMuted, &jetbrains_mono_14, true);
      lv_obj_align(lbl, card, LV_ALIGN_CENTER, 0, 0);
    } else {
      for (uint8_t i = 0u; i < cnt; ++i) {
        const auto& h = sv.history[i];
        const lv_coord_t y = static_cast<lv_coord_t>(38 + i * 40);
        lv_obj_t* row = BentoUi::MakeCard(scr, 4, y, 232, 36, 8, BentoUi::kSurface, BentoUi::kBarBorder, 1);
        const auto sp = static_cast<PetController::Species>(h.species % PetController::kSpeciesCount);
        const auto dc = static_cast<PetController::DeathCause>(h.cause);
        const lv_color_t col = (dc == PetController::DeathCause::OldAge) ? BentoUi::kGreen : BentoUi::kCoral;

        lv_obj_t* l1 = BentoUi::MakeLabel(row, "", LV_COLOR_WHITE, &jetbrains_mono_14, false);
        lv_label_set_text_fmt(l1, "#%u %s", static_cast<unsigned>(h.generation), PetController::SpeciesName(sp));
        lv_obj_align(l1, row, LV_ALIGN_IN_LEFT_MID, 7, 0);

        lv_obj_t* l2 = BentoUi::MakeLabel(row, "", col, &jetbrains_mono_14, false);
        lv_label_set_text_fmt(l2, "%s %ud", PetController::CauseText(dc), static_cast<unsigned>(h.daysLived));
        lv_obj_align(l2, row, LV_ALIGN_IN_RIGHT_MID, -7, 0);
      }
    }

    lv_obj_t* foot = BentoUi::MakeCard(scr, 4, 203, 232, 34, 8, BentoUi::kBarBg, BentoUi::kBorder, 1);
    lblFooter = BentoUi::MakeLabel(foot, "", BentoUi::kMuted, &jetbrains_mono_14, false);
    lv_label_set_text_fmt(lblFooter,
                          "Best lifespan: %ud",
                          static_cast<unsigned>(sv.bestAgeDays));
    lv_obj_align(lblFooter, foot, LV_ALIGN_CENTER, 0, 0);
  }
}

void Tamagotchi::RefreshHabitat() {
  if (view != View::Habitat || petController.GetStage() != PetController::Stage::Alive) {
    return;
  }

  const auto& sv = petController.GetSave();
  const uint32_t nowUnix = CurrentUnix();
  const uint8_t ageDays = petController.GetAgeDays(nowUnix);
  const uint8_t hour = dateTimeController.Hours();
  const bool lucidSleep = (lucidController != nullptr && lucidController->IsSleeping());
  const auto mood = petController.GetMood(hour, lucidSleep);
  const bool danger = (mood == PetController::Mood::Critical);
  const bool stressed = danger || (mood == PetController::Mood::Stressed);

  // Title: SPECIES D<age>
  char upperName[12] {};
  const char* spName = PetController::SpeciesName(petController.GetSpecies());
  for (size_t i = 0; i < 10 && spName[i] != '\0'; ++i) {
    const char c = spName[i];
    upperName[i] = (c >= 'a' && c <= 'z') ? static_cast<char>(c - 32) : c;
  }
  lv_label_set_text_fmt(lblTitle, "%s D%u", upperName, static_cast<unsigned>(ageDays));
  lv_obj_set_style_local_text_color(
    lblTitle, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, stressed ? BentoUi::kCoral : BentoUi::kCyan);
  lv_obj_set_style_local_border_color(
    cardStage, LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, stressed ? BentoUi::kCoral : BentoUi::kBorder);

  // Environment tag + contextual mood message
  const uint8_t uvTenths = (systemTask != nullptr) ? systemTask->GetCurrentUvTenths() : 0u;
  int16_t roomTempX10 = 0;
  const bool hasRoom = HasIndoorTemp(roomTempX10);
  const bool charging = batteryController.IsPowerPresent();
  bool rainy = false;
  bool snowy = false;
  if (weatherService != nullptr) {
    const auto curW = weatherService->Current();
    if (curW.has_value()) {
      const auto ic = curW->iconId;
      rainy = (ic == Controllers::SimpleWeatherService::Icons::CloudShowerHeavy ||
               ic == Controllers::SimpleWeatherService::Icons::CloudSunRain ||
               ic == Controllers::SimpleWeatherService::Icons::Thunderstorm);
      snowy = (ic == Controllers::SimpleWeatherService::Icons::Snow);
    }
  }

  lv_color_t tagCol = BentoUi::kGreen;
  lv_color_t tagBg = BentoUi::kGreenBg;
  char tagText[12] = "ZEN";

  if (danger) {
    std::snprintf(tagText, sizeof(tagText), "SOS!");
    tagCol = BentoUi::kCoral;
    tagBg = BentoUi::kCoralBg;
  } else if (stressed) {
    std::snprintf(tagText, sizeof(tagText), "STR!");
    tagCol = BentoUi::kCoral;
    tagBg = BentoUi::kCoralBg;
  } else if (mood == PetController::Mood::Sleeping) {
    std::snprintf(tagText, sizeof(tagText), "ZZZ");
    tagCol = BentoUi::kIndigo;
    tagBg = BentoUi::kIndigoBg;
  } else if (charging) {
    std::snprintf(tagText, sizeof(tagText), "CHG+");
    tagCol = BentoUi::kGreen;
    tagBg = BentoUi::kGreenBg;
  } else if (uvTenths >= 30u) {
    std::snprintf(tagText, sizeof(tagText), "UV %u", static_cast<unsigned>(uvTenths / 10u));
    tagCol = BentoUi::kAmber;
    tagBg = BentoUi::kAmberBg;
  } else if (rainy) {
    std::snprintf(tagText, sizeof(tagText), "RAIN");
    tagCol = BentoUi::kCyan;
    tagBg = BentoUi::kCyanBg;
  } else if (hasRoom) {
    const bool fahrenheit = (settingsController.GetWeatherFormat() == Controllers::Settings::WeatherFormat::Imperial);
    if (fahrenheit) {
      const int f = (roomTempX10 * 9) / 50 + 32;
      std::snprintf(tagText, sizeof(tagText), "%dF", f);
    } else {
      std::snprintf(tagText, sizeof(tagText), "%d.%dC", roomTempX10 / 10, std::abs(roomTempX10 % 10));
    }
    tagCol = (roomTempX10 < 190) ? BentoUi::kCyan : ((roomTempX10 > 250) ? BentoUi::kAmber : BentoUi::kGreen);
    tagBg = (roomTempX10 < 190) ? BentoUi::kCyanBg : ((roomTempX10 > 250) ? BentoUi::kAmberBg : BentoUi::kGreenBg);
  }

  BentoUi::StyleCard(pillTag, tagBg, tagCol, 1, 6);
  lv_obj_set_style_local_text_color(lblTag, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, tagCol);
  lv_label_set_text(lblTag, tagText);
  lv_obj_align(lblTag, pillTag, LV_ALIGN_CENTER, 0, 0);

  // 5 mini stat pips: FD, FN, FT, RS, CalmHeadroom (100 - STRESS)
  const uint8_t pipVals[5] = {
    sv.food,
    sv.fun,
    sv.fit,
    sv.rest,
    static_cast<uint8_t>(100u - std::min<uint8_t>(sv.stress, 100u)),
  };
  const lv_color_t pipCols[5] = {
    (sv.food >= 35u) ? BentoUi::kGreen : BentoUi::kCoral,
    (sv.fun >= 35u) ? BentoUi::kCyan : BentoUi::kAmber,
    (sv.fit >= 35u) ? BentoUi::kGreen : BentoUi::kMuted,
    (sv.rest >= 35u) ? BentoUi::kIndigo : BentoUi::kAmber,
    (sv.stress >= 65u) ? BentoUi::kCoral : ((sv.stress >= 35u) ? BentoUi::kAmber : BentoUi::kGreen),
  };
  for (uint8_t i = 0u; i < 5u; ++i) {
    if (pipFills[i] != nullptr) {
      const lv_coord_t w = static_cast<lv_coord_t>(std::max<int>(4, (38 * pipVals[i] + 50) / 100));
      lv_obj_set_width(pipFills[i], w);
      lv_obj_set_style_local_bg_color(pipFills[i], LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, pipCols[i]);
    }
  }

  // Mood status pill text
  const TickType_t nowTick = xTaskGetTickCount();
  const char* moodStr = "Content & steady";
  lv_color_t moodCol = BentoUi::kCyan;

  if (toastBuf[0] != '\0' && static_cast<int32_t>(toastUntilTick - nowTick) > 0) {
    moodStr = toastBuf;
    moodCol = BentoUi::kGreen;
  } else {
    toastBuf[0] = '\0';
    if (danger) {
      moodStr = (sv.food <= 15u) ? "Starving! Feed now!" : "Danger! Meditate/Feed";
      moodCol = BentoUi::kCoral;
    } else if (mood == PetController::Mood::Sleeping) {
      moodStr = "Deep sleep Zzz";
      moodCol = BentoUi::kIndigo;
    } else if (mood == PetController::Mood::Stressed) {
      moodStr = "Stressed! Med/Pom";
      moodCol = BentoUi::kCoral;
    } else if (mood == PetController::Mood::Hungry) {
      moodStr = "Hungry! Cook or Feed";
      moodCol = BentoUi::kAmber;
    } else if (charging) {
      moodStr = "Sipping 5V juice!";
      moodCol = BentoUi::kGreen;
    } else if (rainy) {
      moodStr = "Rainy! Umbrella out";
      moodCol = BentoUi::kCyan;
    } else if (snowy) {
      moodStr = "Snowy day outside!";
      moodCol = LV_COLOR_WHITE;
    } else if (uvTenths >= 30u) {
      moodStr = "Bright UV! Shades on";
      moodCol = BentoUi::kAmber;
    } else if (hasRoom && roomTempX10 < 190) {
      moodStr = "Chilly! Cozy scarf";
      moodCol = LV_COLOR_WHITE;
    } else if (hasRoom && roomTempX10 > 250) {
      moodStr = "Warm room! Phew";
      moodCol = BentoUi::kAmber;
    } else if (mood == PetController::Mood::Happy) {
      moodStr = "Zen & well-fed!";
      moodCol = BentoUi::kGreen;
    }
  }

  BentoUi::StyleCard(pillMood, stressed ? BentoUi::kCoralBg : BentoUi::kBarBg, stressed ? BentoUi::kCoral : BentoUi::kBarBorder, 1, 7);
  lv_obj_set_style_local_text_color(lblMood, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, moodCol);
  lv_label_set_text(lblMood, moodStr);
  lv_obj_align(lblMood, pillMood, LV_ALIGN_CENTER, 0, 0);
}

void Tamagotchi::RefreshStats() {
  if (view != View::Stats) {
    return;
  }
  const auto& sv = petController.GetSave();
  const uint32_t nowUnix = CurrentUnix();
  const uint8_t ageDays = petController.GetAgeDays(nowUnix);

  const lv_color_t tagCol = (sv.stress < 35u) ? BentoUi::kGreen : ((sv.stress < 65u) ? BentoUi::kAmber : BentoUi::kCoral);
  const lv_color_t tagBg = (sv.stress < 35u) ? BentoUi::kGreenBg : ((sv.stress < 65u) ? BentoUi::kAmberBg : BentoUi::kCoralBg);
  BentoUi::StyleCard(pillTag, tagBg, tagCol, 1, 6);
  lv_obj_set_style_local_text_color(lblTag, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, tagCol);
  lv_label_set_text_fmt(lblTag, "G#%u D%u", static_cast<unsigned>(sv.generation), static_cast<unsigned>(ageDays));
  lv_obj_align(lblTag, pillTag, LV_ALIGN_CENTER, 0, 0);

  const uint8_t vals[5] = {sv.food, sv.fun, sv.fit, sv.rest, sv.stress};
  const lv_color_t cols[5] = {
    (sv.food >= 35u) ? BentoUi::kGreen : BentoUi::kCoral,
    (sv.fun >= 35u) ? BentoUi::kCyan : BentoUi::kAmber,
    (sv.fit >= 35u) ? BentoUi::kGreen : BentoUi::kMuted,
    (sv.rest >= 35u) ? BentoUi::kIndigo : BentoUi::kAmber,
    (sv.stress >= 65u) ? BentoUi::kCoral : ((sv.stress >= 35u) ? BentoUi::kAmber : BentoUi::kGreen),
  };

  for (uint8_t i = 0u; i < 5u; ++i) {
    if (statFills[i] != nullptr) {
      const lv_coord_t w = static_cast<lv_coord_t>(std::max<int>(6, (112 * vals[i] + 50) / 100));
      lv_obj_set_width(statFills[i], w);
      lv_obj_set_style_local_bg_color(statFills[i], LV_OBJ_PART_MAIN, LV_STATE_DEFAULT, cols[i]);
    }
    if (statVals[i] != nullptr) {
      lv_obj_set_style_local_text_color(statVals[i], LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, cols[i]);
      lv_label_set_text_fmt(statVals[i], "%u", static_cast<unsigned>(vals[i]));
      lv_obj_realign(statVals[i]);
    }
  }

  if (lblFooter != nullptr) {
    lv_label_set_text_fmt(lblFooter,
                          "SPAN ~%uD | DEX %u/6",
                          static_cast<unsigned>(petController.GetMaxLifespanDays()),
                          static_cast<unsigned>(petController.CountSpeciesRaised()));
    lv_obj_realign(lblFooter);
  }
}

void Tamagotchi::Refresh() {
  animPhase = static_cast<uint8_t>((animPhase + 1u) & 3u);

  // Hot-reload /tama_res.dat automatically if HA syncs it while the app is open
  if (!resValid) {
    const TickType_t now = xTaskGetTickCount();
    if (static_cast<int32_t>(now - nextResRetryTick) >= 0) {
      nextResRetryTick = now + pdMS_TO_TICKS(5000);
      CheckResourcePack();
    }
  }

  const auto curStage = petController.GetStage();
  if (curStage != renderedStage) {
    renderedStage = curStage;
    SwitchView((curStage == PetController::Stage::Dead) ? View::Memorial : View::Habitat);
    return;
  }

  if (view == View::Habitat) {
    if (curStage == PetController::Stage::Alive) {
      RefreshHabitat();
    }
    if (spriteCanvas != nullptr) {
      lv_obj_invalidate(spriteCanvas);
    }
  } else if (view == View::Stats) {
    RefreshStats();
  } else if (view == View::Memorial && spriteCanvas != nullptr) {
    lv_obj_invalidate(spriteCanvas);
  }
}

void Tamagotchi::OnUiEvent(lv_obj_t* obj, lv_event_t /*event*/) {
  const auto stage = petController.GetStage();

  if (obj == btnBack) {
    motorController.RunUiHaptic(10);
    SwitchView((stage == PetController::Stage::Dead) ? View::Memorial : View::Habitat);
    return;
  }

  if (view == View::Habitat) {
    if (stage == PetController::Stage::Egg && obj == btnPrimary) {
      petController.HatchEgg(CurrentUnix(), xTaskGetTickCount(), true);
      motorController.RunUiHaptic(28);
      std::snprintf(toastBuf, sizeof(toastBuf), "Hatched %s!", PetController::SpeciesName(petController.GetSpecies()));
      toastUntilTick = xTaskGetTickCount() + pdMS_TO_TICKS(3500);
      BuildCurrentView();
      return;
    }
    if (stage == PetController::Stage::Alive) {
      if (obj == btnPrimary) {
        if (petController.ManualFeed(true)) {
          motorController.RunUiHaptic(18);
          std::snprintf(toastBuf, sizeof(toastBuf), "Yum! +35 Food");
        } else {
          motorController.RunUiHaptic(10);
          std::snprintf(toastBuf, sizeof(toastBuf), "Already full!");
        }
        toastUntilTick = xTaskGetTickCount() + pdMS_TO_TICKS(2500);
        RefreshHabitat();
        if (spriteCanvas != nullptr) {
          lv_obj_invalidate(spriteCanvas);
        }
        return;
      }
      if (obj == btnSecondary) {
        motorController.RunUiHaptic(10);
        SwitchView(View::Stats);
        return;
      }
    }
  } else if (view == View::Memorial) {
    if (obj == btnPrimary) {
      petController.PrepareNewEgg(true);
      motorController.RunUiHaptic(20);
      SwitchView(View::Habitat);
      return;
    }
    if (obj == btnSecondary) {
      motorController.RunUiHaptic(10);
      SwitchView(View::History);
      return;
    }
  }
}

bool Tamagotchi::OnTouchEvent(TouchEvents event) {
  const auto stage = petController.GetStage();
  if (view == View::Habitat && stage == PetController::Stage::Alive && event == TouchEvents::SwipeLeft) {
    motorController.RunUiHaptic(10);
    SwitchView(View::Stats);
    return true;
  }
  if (view == View::Stats && (event == TouchEvents::SwipeRight || event == TouchEvents::SwipeDown)) {
    motorController.RunUiHaptic(10);
    SwitchView(View::Habitat);
    return true;
  }
  if (view == View::History && (event == TouchEvents::SwipeRight || event == TouchEvents::SwipeDown)) {
    motorController.RunUiHaptic(10);
    SwitchView((stage == PetController::Stage::Dead) ? View::Memorial : View::Habitat);
    return true;
  }
  return false;
}

bool Tamagotchi::OnButtonPushed() {
  if (view == View::Stats || view == View::History) {
    SwitchView((petController.GetStage() == PetController::Stage::Dead) ? View::Memorial : View::Habitat);
    return true;
  }
  return false;
}

void Tamagotchi::DrawCanvas(lv_obj_t* obj, const lv_area_t* clipArea) {
  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.bg_opa = LV_OPA_COVER;
  dsc.border_width = 0;
  dsc.radius = 0;

  const lv_coord_t baseX = obj->coords.x1;
  const lv_coord_t baseY = obj->coords.y1;

  // Ground shadow ellipse under egg/pet/gravestone
  dsc.radius = LV_RADIUS_CIRCLE;
  DrawPxRect(static_cast<lv_coord_t>(baseX + 70), static_cast<lv_coord_t>(baseY + 90), 84, 12, BentoUi::kBarBg, clipArea, dsc);
  dsc.radius = 0;

  const auto stage = petController.GetStage();

  // Select target sprite from LittleFS /tama_res.dat
  bool haveSprite = false;
  lv_coord_t sprX = static_cast<lv_coord_t>(baseX + 64); // 32*3 = 96px centered in 224px
  lv_coord_t sprY = static_cast<lv_coord_t>(baseY + 4);

  const uint8_t hour = dateTimeController.Hours();
  const bool lucidSleep = (lucidController != nullptr && lucidController->IsSleeping());
  const auto mood = petController.GetMood(hour, lucidSleep);
  const TickType_t nowTick = xTaskGetTickCount();
  const bool justFed = (petController.LastFedTick() != 0u) && ((nowTick - petController.LastFedTick()) < pdMS_TO_TICKS(3500));

  if (stage == PetController::Stage::Egg) {
    const int8_t wobble = (animPhase == 1u) ? -3 : ((animPhase == 3u) ? 3 : 0);
    sprX = static_cast<lv_coord_t>(sprX + wobble);
    sprY = static_cast<lv_coord_t>(baseY + 10);
    haveSprite = LoadSprite(6u, kSpriteEgg);
  } else if (stage == PetController::Stage::Dead) {
    sprY = static_cast<lv_coord_t>(baseY + 10);
    const uint8_t spr =
      (petController.GetDeathCause() == PetController::DeathCause::OldAge) ? kSpriteTombHalo : kSpriteTombPlain;
    haveSprite = LoadSprite(7u, spr);
  } else {
    const auto spIdx = static_cast<uint8_t>(petController.GetSpecies());
    uint8_t frame = (animPhase & 1u); // 0=Idle1, 1=Idle2
    if (mood == PetController::Mood::Sleeping) {
      frame = 4u;
    } else if (mood == PetController::Mood::Critical || mood == PetController::Mood::Stressed) {
      frame = 3u;
      sprX = static_cast<lv_coord_t>(sprX + ((animPhase & 1u) ? 2 : -2));
    } else if (justFed || mood == PetController::Mood::Happy) {
      frame = (animPhase & 1u) ? 2u : 0u;
      if (animPhase & 1u) {
        sprY = static_cast<lv_coord_t>(sprY - 3);
      }
    } else if (animPhase & 1u) {
      sprY = static_cast<lv_coord_t>(sprY + 2);
    }
    haveSprite = LoadSprite(spIdx, static_cast<uint8_t>(spIdx * kFramesPerSpecies + frame));
  }

  if (haveSprite) {
    // Horizontal run-merged 32x32 @ 3x blitter (~95 rect draws instead of 1024)
    for (uint8_t r = 0u; r < 32u; ++r) {
      const uint8_t* rowBytes = &activePixels[r * 16u];
      uint8_t c = 0u;
      while (c < 32u) {
        const uint8_t b = rowBytes[c >> 1u];
        const uint8_t idx = ((c & 1u) == 0u) ? static_cast<uint8_t>(b >> 4u) : static_cast<uint8_t>(b & 0x0Fu);
        if (idx == 0u) {
          ++c;
          continue;
        }
        uint8_t cEnd = c;
        while (cEnd + 1u < 32u) {
          const uint8_t nb = rowBytes[(cEnd + 1u) >> 1u];
          const uint8_t nIdx = (((cEnd + 1u) & 1u) == 0u) ? static_cast<uint8_t>(nb >> 4u) : static_cast<uint8_t>(nb & 0x0Fu);
          if (nIdx != idx) {
            break;
          }
          ++cEnd;
        }
        DrawPxRect(static_cast<lv_coord_t>(sprX + c * 3),
                   static_cast<lv_coord_t>(sprY + r * 3),
                   static_cast<lv_coord_t>((cEnd - c + 1u) * 3),
                   3,
                   activePalette[idx],
                   clipArea,
                   dsc);
        c = static_cast<uint8_t>(cEnd + 1u);
      }
    }
  } else if (stage == PetController::Stage::Egg) {
    // Built-in 2-bit 28x24 Spotted Yoshi Egg fallback @ 3x (84x72)
    const lv_color_t pal2[4] = {
      LV_COLOR_BLACK,
      LV_COLOR_MAKE(0x10, 0x16, 0x1F),
      BentoUi::kGreen,
      LV_COLOR_WHITE,
    };
    const lv_coord_t ex = static_cast<lv_coord_t>(sprX + 6);
    const lv_coord_t ey = static_cast<lv_coord_t>(baseY + 14);
    for (uint8_t r = 0u; r < 24u; ++r) {
      uint8_t c = 0u;
      while (c < 28u) {
        const uint8_t shift = static_cast<uint8_t>(6u - ((c & 3u) * 2u));
        const uint8_t idx = static_cast<uint8_t>((kRomEgg28[r][c >> 2u] >> shift) & 0x03u);
        if (idx == 0u) {
          ++c;
          continue;
        }
        uint8_t cEnd = c;
        while (cEnd + 1u < 28u) {
          const uint8_t nShift = static_cast<uint8_t>(6u - (((cEnd + 1u) & 3u) * 2u));
          const uint8_t nIdx = static_cast<uint8_t>((kRomEgg28[r][(cEnd + 1u) >> 2u] >> nShift) & 0x03u);
          if (nIdx != idx) {
            break;
          }
          ++cEnd;
        }
        DrawPxRect(static_cast<lv_coord_t>(ex + c * 3),
                   static_cast<lv_coord_t>(ey + r * 3),
                   static_cast<lv_coord_t>((cEnd - c + 1u) * 3),
                   3,
                   pal2[idx],
                   clipArea,
                   dsc);
        c = static_cast<uint8_t>(cEnd + 1u);
      }
    }
  } else if (stage == PetController::Stage::Dead) {
    // Minimal vector gravestone fallback before /tama_res.dat syncs
    dsc.radius = 12;
    DrawPxRect(static_cast<lv_coord_t>(baseX + 86), static_cast<lv_coord_t>(baseY + 28), 52, 62, BentoUi::kMuted, clipArea, dsc);
    dsc.radius = 2;
    DrawPxRect(static_cast<lv_coord_t>(baseX + 78), static_cast<lv_coord_t>(baseY + 84), 68, 10, BentoUi::kBorder, clipArea, dsc);
    dsc.radius = 0;
  } else {
    // Cute rounded fallback blob before /tama_res.dat syncs
    dsc.radius = 22;
    DrawPxRect(static_cast<lv_coord_t>(sprX + 18), static_cast<lv_coord_t>(sprY + 24), 60, 56, BentoUi::kCyan, clipArea, dsc);
    dsc.radius = 3;
    DrawPxRect(static_cast<lv_coord_t>(sprX + 32), static_cast<lv_coord_t>(sprY + 42), 8, 8, BentoUi::kBarBg, clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(sprX + 56), static_cast<lv_coord_t>(sprY + 42), 8, 8, BentoUi::kBarBg, clipArea, dsc);
    dsc.radius = 0;
  }

  // Live passive watch overlays when Alive!
  if (stage != PetController::Stage::Alive) {
    return;
  }

  // 1. Just fed floating pixel heart (top-left of pet)
  if (justFed) {
    const lv_coord_t hx = static_cast<lv_coord_t>(baseX + 26);
    const lv_coord_t hy = static_cast<lv_coord_t>(baseY + 18 - (animPhase & 1u) * 4);
    DrawPxRect(hx, hy, 6, 6, BentoUi::kCoral, clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(hx + 9), hy, 6, 6, BentoUi::kCoral, clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(hx - 3), static_cast<lv_coord_t>(hy + 3), 21, 6, BentoUi::kCoral, clipArea, dsc);
    DrawPxRect(hx, static_cast<lv_coord_t>(hy + 9), 15, 3, BentoUi::kCoral, clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(hx + 3), static_cast<lv_coord_t>(hy + 12), 9, 3, BentoUi::kCoral, clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(hx + 6), static_cast<lv_coord_t>(hy + 15), 3, 3, BentoUi::kCoral, clipArea, dsc);
  }

  // 2. Unread notifications '!' speech badge (top-left)
  if (!justFed && notificationManager.NbNotifications() > 0u) {
    const lv_coord_t bx = static_cast<lv_coord_t>(baseX + 20);
    const lv_coord_t by = static_cast<lv_coord_t>(baseY + 12);
    dsc.radius = 4;
    DrawPxRect(bx, by, 18, 22, BentoUi::kAmberBg, clipArea, dsc);
    dsc.radius = 0;
    DrawPxRect(static_cast<lv_coord_t>(bx + 7), static_cast<lv_coord_t>(by + 4), 4, 9, BentoUi::kAmber, clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(bx + 7), static_cast<lv_coord_t>(by + 15), 4, 4, BentoUi::kAmber, clipArea, dsc);
  }

  // 3. Weather overlays: Rain umbrella + drops OR Snowflakes
  if (weatherService != nullptr) {
    const auto curW = weatherService->Current();
    if (curW.has_value()) {
      const auto ic = curW->iconId;
      const bool rainy = (ic == Controllers::SimpleWeatherService::Icons::CloudShowerHeavy ||
                          ic == Controllers::SimpleWeatherService::Icons::CloudSunRain ||
                          ic == Controllers::SimpleWeatherService::Icons::Thunderstorm);
      const bool snowy = (ic == Controllers::SimpleWeatherService::Icons::Snow);
      if (rainy) {
        const lv_coord_t ux = static_cast<lv_coord_t>(baseX + 168);
        const lv_coord_t uy = static_cast<lv_coord_t>(baseY + 14);
        DrawPxRect(static_cast<lv_coord_t>(ux + 8), uy, 12, 3, BentoUi::kCyan, clipArea, dsc);
        DrawPxRect(static_cast<lv_coord_t>(ux + 4), static_cast<lv_coord_t>(uy + 3), 20, 3, BentoUi::kCyan, clipArea, dsc);
        DrawPxRect(ux, static_cast<lv_coord_t>(uy + 6), 28, 4, BentoUi::kCyan, clipArea, dsc);
        DrawPxRect(static_cast<lv_coord_t>(ux + 13), static_cast<lv_coord_t>(uy + 10), 3, 12, BentoUi::kAmber, clipArea, dsc);
        DrawPxRect(static_cast<lv_coord_t>(ux + 9), static_cast<lv_coord_t>(uy + 20), 7, 3, BentoUi::kAmber, clipArea, dsc);

        const lv_coord_t dropShift = static_cast<lv_coord_t>((animPhase & 1u) * 6);
        DrawPxRect(static_cast<lv_coord_t>(baseX + 16), static_cast<lv_coord_t>(baseY + 18 + dropShift), 2, 7, BentoUi::kCyan, clipArea, dsc);
        DrawPxRect(static_cast<lv_coord_t>(baseX + 36), static_cast<lv_coord_t>(baseY + 46 + dropShift), 2, 7, BentoUi::kCyan, clipArea, dsc);
        DrawPxRect(static_cast<lv_coord_t>(baseX + 202), static_cast<lv_coord_t>(baseY + 42 + dropShift), 2, 7, BentoUi::kCyan, clipArea, dsc);
      } else if (snowy) {
        const lv_coord_t sy = static_cast<lv_coord_t>((animPhase & 1u) * 5);
        DrawPxRect(static_cast<lv_coord_t>(baseX + 20), static_cast<lv_coord_t>(baseY + 20 + sy), 4, 4, LV_COLOR_WHITE, clipArea, dsc);
        DrawPxRect(static_cast<lv_coord_t>(baseX + 42), static_cast<lv_coord_t>(baseY + 54 + sy), 3, 3, LV_COLOR_WHITE, clipArea, dsc);
        DrawPxRect(static_cast<lv_coord_t>(baseX + 184), static_cast<lv_coord_t>(baseY + 24 + sy), 4, 4, LV_COLOR_WHITE, clipArea, dsc);
        DrawPxRect(static_cast<lv_coord_t>(baseX + 200), static_cast<lv_coord_t>(baseY + 58 + sy), 3, 3, LV_COLOR_WHITE, clipArea, dsc);
      }
    }
  }

  // 4. Charging 5V juice box + lightning bolt (bottom-right of habitat)
  if (batteryController.IsPowerPresent()) {
    const lv_coord_t jx = static_cast<lv_coord_t>(baseX + 178);
    const lv_coord_t jy = static_cast<lv_coord_t>(baseY + 62);
    DrawPxRect(static_cast<lv_coord_t>(jx + 4), static_cast<lv_coord_t>(jy - 6), 3, 6, BentoUi::kAmber, clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(jx + 6), static_cast<lv_coord_t>(jy - 8), 6, 3, BentoUi::kAmber, clipArea, dsc);
    dsc.radius = 3;
    DrawPxRect(jx, jy, 20, 26, BentoUi::kCyan, clipArea, dsc);
    dsc.radius = 0;
    DrawPxRect(static_cast<lv_coord_t>(jx + 8), static_cast<lv_coord_t>(jy + 5), 6, 6, BentoUi::kAmber, clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(jx + 6), static_cast<lv_coord_t>(jy + 11), 8, 4, BentoUi::kAmber, clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(jx + 6), static_cast<lv_coord_t>(jy + 15), 5, 6, BentoUi::kAmber, clipArea, dsc);
  }

  // 5. Outdoor high UV (>= 3.0) cool pixel shades when awake!
  if (mood != PetController::Mood::Sleeping && systemTask != nullptr && systemTask->GetCurrentUvTenths() >= 30u) {
    static constexpr int8_t kEyeRow[PetController::kSpeciesCount] = {14, 10, 11, 10, 10, 9};
    const uint8_t sp = static_cast<uint8_t>(petController.GetSpecies());
    const lv_coord_t gy = static_cast<lv_coord_t>(sprY + kEyeRow[sp] * 3);
    const lv_coord_t gx = static_cast<lv_coord_t>(sprX + 18);
    DrawPxRect(gx, gy, 60, 3, LV_COLOR_MAKE(0x10, 0x14, 0x1E), clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(gx + 3), static_cast<lv_coord_t>(gy + 3), 21, 9, LV_COLOR_MAKE(0x18, 0x20, 0x30), clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(gx + 36), static_cast<lv_coord_t>(gy + 3), 21, 9, LV_COLOR_MAKE(0x18, 0x20, 0x30), clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(gx + 6), static_cast<lv_coord_t>(gy + 3), 6, 3, LV_COLOR_WHITE, clipArea, dsc);
    DrawPxRect(static_cast<lv_coord_t>(gx + 39), static_cast<lv_coord_t>(gy + 3), 6, 3, LV_COLOR_WHITE, clipArea, dsc);
  }

  // 6. Indoor HA room temperature: < 19.0C cozy red scarf, > 25.0C sweat drop
  int16_t roomX10 = 0;
  if (HasIndoorTemp(roomX10)) {
    if (roomX10 < 190) {
      static constexpr int8_t kNeckRow[PetController::kSpeciesCount] = {20, 18, 19, 18, 17, 15};
      const uint8_t sp = static_cast<uint8_t>(petController.GetSpecies());
      const lv_coord_t sy = static_cast<lv_coord_t>(sprY + kNeckRow[sp] * 3);
      const lv_coord_t sx = static_cast<lv_coord_t>(sprX + 18);
      const lv_color_t red = LV_COLOR_MAKE(0xE1, 0x1D, 0x48);
      DrawPxRect(sx, sy, 60, 8, red, clipArea, dsc);
      DrawPxRect(static_cast<lv_coord_t>(sx + 10), static_cast<lv_coord_t>(sy + 2), 8, 4, LV_COLOR_WHITE, clipArea, dsc);
      DrawPxRect(static_cast<lv_coord_t>(sx + 34), static_cast<lv_coord_t>(sy + 2), 8, 4, LV_COLOR_WHITE, clipArea, dsc);
      DrawPxRect(static_cast<lv_coord_t>(sx + 38), static_cast<lv_coord_t>(sy + 8), 10, 12, red, clipArea, dsc);
    } else if (roomX10 > 250 && mood != PetController::Mood::Sleeping) {
      DrawPxRect(static_cast<lv_coord_t>(sprX + 78), static_cast<lv_coord_t>(sprY + 18), 5, 9, BentoUi::kCyan, clipArea, dsc);
      DrawPxRect(static_cast<lv_coord_t>(sprX + 77), static_cast<lv_coord_t>(sprY + 24), 7, 5, BentoUi::kCyan, clipArea, dsc);
    }
  }
}
