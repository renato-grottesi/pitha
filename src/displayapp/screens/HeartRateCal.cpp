#include "displayapp/screens/HeartRateCal.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <FreeRTOS.h>
#include <task.h>
#include "displayapp/InfiniTimeTheme.h"

using namespace Pinetime::Applications::Screens;

namespace {
  void CalBtnEventHandler(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<HeartRateCal*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnButtonEvent(obj, event);
    }
  }

  bool IsRunFileName(const char* name) {
    if (name == nullptr) {
      return false;
    }
    const size_t len = std::strlen(name);
    return len >= 6 && name[0] == 'r' && std::strcmp(name + len - 4, ".bin") == 0;
  }
}

HeartRateCal::HeartRateCal(Controllers::HeartRateController& heartRateController,
                           Controllers::MotorController& motorController,
                           Controllers::DateTime& dateTimeController,
                           Controllers::FS& filesystem,
                           System::SystemTask& systemTask)
  : heartRateController {heartRateController},
    motorController {motorController},
    dateTimeController {dateTimeController},
    filesystem {filesystem},
    wakeLock(systemTask) {
  filesystem.DirCreate(CalDirPath);
  filesystem.FileDelete(TempFilePath);
  savedRunsCount = CountSavedRuns();
  BuildReadyUI();
  taskRefresh = lv_task_create(RefreshTaskCallback, 100, LV_TASK_PRIO_MID, this);
}

HeartRateCal::~HeartRateCal() {
  if (taskRefresh != nullptr) {
    lv_task_del(taskRefresh);
    taskRefresh = nullptr;
  }
  AbortRecording();
  wakeLock.Release();
  lv_obj_clean(lv_scr_act());
}

bool HeartRateCal::OnTouchEvent(TouchEvents event) {
  // Prevent accidental swipe-exit while counting a 60s pulse (physical button still exits)
  if (uiState == UiState::Recording && (event == TouchEvents::SwipeDown || event == TouchEvents::SwipeUp)) {
    return true;
  }
  return false;
}

void HeartRateCal::TransitionTo(UiState nextState) {
  pendingState = nextState;
  hasPendingTransition = true;
}

void HeartRateCal::BuildReadyUI() {
  lv_obj_clean(lv_scr_act());
  btnPreset = btnStart = btnClear = btnCancel = btnMinus10 = btnMinus1 = btnPlus1 = btnPlus10 = btnDiscard = btnSave = btnNewRun = nullptr;
  labelPreset = labelClear = labelSavedInfo = labelCountdown = labelLiveStats = labelBeats = labelSave = nullptr;
  confirmClear = false;
  uiState = UiState::Ready;

  lv_obj_t* title = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(title, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, Colors::highlight);
  lv_label_set_text_static(title, "HR Calibrate");
  lv_obj_align(title, nullptr, LV_ALIGN_IN_TOP_MID, 0, 8);

  labelSavedInfo = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(labelSavedInfo, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_SILVER);
  lv_label_set_text_fmt(labelSavedInfo, "Saved: %u", static_cast<unsigned>(savedRunsCount));
  if (savedRunsCount > 0) {
    lv_obj_align(labelSavedInfo, nullptr, LV_ALIGN_IN_TOP_LEFT, 14, 42);

    btnClear = lv_btn_create(lv_scr_act(), nullptr);
    btnClear->user_data = this;
    lv_obj_set_size(btnClear, 78, 32);
    lv_obj_set_style_local_radius(btnClear, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, 8);
    lv_obj_set_style_local_bg_color(btnClear, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_MAKE(0x60, 0x20, 0x20));
    lv_obj_set_event_cb(btnClear, CalBtnEventHandler);
    lv_obj_align(btnClear, nullptr, LV_ALIGN_IN_TOP_RIGHT, -12, 36);
    labelClear = lv_label_create(btnClear, nullptr);
    lv_label_set_text_static(labelClear, "Clear");
  } else {
    lv_obj_align(labelSavedInfo, nullptr, LV_ALIGN_IN_TOP_MID, 0, 40);
  }

  lv_obj_t* presetHint = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(presetHint, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_GRAY);
  lv_label_set_text_static(presetHint, "Sensor preset:");
  lv_obj_align(presetHint, nullptr, LV_ALIGN_IN_TOP_MID, 0, 78);

  btnPreset = lv_btn_create(lv_scr_act(), nullptr);
  btnPreset->user_data = this;
  lv_obj_set_size(btnPreset, 220, 48);
  lv_obj_set_style_local_radius(btnPreset, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, 10);
  lv_obj_set_style_local_bg_color(btnPreset, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, Colors::bgAlt);
  lv_obj_set_event_cb(btnPreset, CalBtnEventHandler);
  lv_obj_align(btnPreset, nullptr, LV_ALIGN_IN_TOP_MID, 0, 104);

  labelPreset = lv_label_create(btnPreset, nullptr);
  lv_label_set_text_fmt(labelPreset, "%u:%s", static_cast<unsigned>(presetId + 1U), Controllers::HrCalPresets[presetId].label);

  btnStart = lv_btn_create(lv_scr_act(), nullptr);
  btnStart->user_data = this;
  lv_obj_set_size(btnStart, 220, 62);
  lv_obj_set_style_local_radius(btnStart, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, 12);
  lv_obj_set_style_local_bg_color(btnStart, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, Colors::green);
  lv_obj_set_event_cb(btnStart, CalBtnEventHandler);
  lv_obj_align(btnStart, nullptr, LV_ALIGN_IN_BOTTOM_MID, 0, -10);

  lv_obj_t* startLbl = lv_label_create(btnStart, nullptr);
  lv_label_set_text_fmt(startLbl, "%s Start 60s", Symbols::play);
}

void HeartRateCal::BuildRecordingUI() {
  lv_obj_clean(lv_scr_act());
  btnPreset = btnStart = btnClear = btnCancel = btnMinus10 = btnMinus1 = btnPlus1 = btnPlus10 = btnDiscard = btnSave = btnNewRun = nullptr;
  labelPreset = labelClear = labelSavedInfo = labelCountdown = labelLiveStats = labelBeats = labelSave = nullptr;
  uiState = UiState::Recording;
  lastShownSec = -1;

  lv_obj_t* title = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(title, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_YELLOW);
  lv_label_set_text_static(title, "Count your pulse!");
  lv_obj_align(title, nullptr, LV_ALIGN_IN_TOP_MID, 0, 6);

  lv_obj_t* sub = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(sub, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_GRAY);
  lv_label_set_text_static(sub, Controllers::HrCalPresets[presetId].label);
  lv_obj_align(sub, nullptr, LV_ALIGN_IN_TOP_MID, 0, 30);

  labelCountdown = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_font(labelCountdown, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, &jetbrains_mono_76);
  lv_obj_set_style_local_text_color(labelCountdown, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
  lv_label_set_text_static(labelCountdown, "60");
  lv_obj_set_auto_realign(labelCountdown, true);
  lv_obj_align(labelCountdown, nullptr, LV_ALIGN_CENTER, 0, -16);

  labelLiveStats = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(labelLiveStats, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_CYAN);
  lv_label_set_text_static(labelLiveStats, "H:--- A:--- HR:--");
  lv_obj_set_auto_realign(labelLiveStats, true);
  lv_obj_align(labelLiveStats, nullptr, LV_ALIGN_IN_BOTTOM_MID, 0, -68);

  btnCancel = lv_btn_create(lv_scr_act(), nullptr);
  btnCancel->user_data = this;
  lv_obj_set_size(btnCancel, 180, 50);
  lv_obj_set_style_local_radius(btnCancel, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, 10);
  lv_obj_set_style_local_bg_color(btnCancel, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_MAKE(0x70, 0x20, 0x20));
  lv_obj_set_event_cb(btnCancel, CalBtnEventHandler);
  lv_obj_align(btnCancel, nullptr, LV_ALIGN_IN_BOTTOM_MID, 0, -8);

  lv_obj_t* cancelLbl = lv_label_create(btnCancel, nullptr);
  lv_label_set_text_static(cancelLbl, "Cancel");
}

void HeartRateCal::BuildEnterBeatsUI() {
  lv_obj_clean(lv_scr_act());
  btnPreset = btnStart = btnClear = btnCancel = btnMinus10 = btnMinus1 = btnPlus1 = btnPlus10 = btnDiscard = btnSave = btnNewRun = nullptr;
  labelPreset = labelClear = labelSavedInfo = labelCountdown = labelLiveStats = labelBeats = labelSave = nullptr;
  uiState = UiState::EnterBeats;

  if (stockBpmCount > 0) {
    const uint32_t avg = (stockBpmSum + (stockBpmCount / 2U)) / stockBpmCount;
    manualBeats = static_cast<uint8_t>(std::clamp<uint32_t>(avg, 40U, 180U));
  } else {
    manualBeats = 70;
  }

  lv_obj_t* title = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(title, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);
  lv_label_set_text_static(title, "Beats counted?");
  lv_obj_align(title, nullptr, LV_ALIGN_IN_TOP_MID, 0, 4);

  lv_obj_t* algoEst = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(algoEst, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_CYAN);
  if (stockBpmCount > 0) {
    const uint32_t avg = (stockBpmSum + (stockBpmCount / 2U)) / stockBpmCount;
    lv_label_set_text_fmt(algoEst, "Watch est: %lu BPM", static_cast<unsigned long>(avg));
  } else {
    lv_label_set_text_static(algoEst, "Watch est: ---");
  }
  lv_obj_align(algoEst, nullptr, LV_ALIGN_IN_TOP_MID, 0, 26);

  labelBeats = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_font(labelBeats, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, &jetbrains_mono_42);
  lv_obj_set_style_local_text_color(labelBeats, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, Colors::highlight);
  lv_obj_set_auto_realign(labelBeats, true);
  lv_obj_align(labelBeats, nullptr, LV_ALIGN_IN_TOP_MID, 0, 48);
  UpdateBeatCountLabel();

  auto makeStepBtn = [&](lv_coord_t x, const char* txt) {
    lv_obj_t* btn = lv_btn_create(lv_scr_act(), nullptr);
    btn->user_data = this;
    lv_obj_set_size(btn, 52, 52);
    lv_obj_set_pos(btn, x, 98);
    lv_obj_set_style_local_radius(btn, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, 10);
    lv_obj_set_style_local_bg_color(btn, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, Colors::bgAlt);
    lv_obj_set_event_cb(btn, CalBtnEventHandler);
    lv_obj_t* lbl = lv_label_create(btn, nullptr);
    lv_label_set_text_static(lbl, txt);
    return btn;
  };

  btnMinus10 = makeStepBtn(8, "-10");
  btnMinus1 = makeStepBtn(66, "-1");
  btnPlus1 = makeStepBtn(124, "+1");
  btnPlus10 = makeStepBtn(182, "+10");

  btnDiscard = lv_btn_create(lv_scr_act(), nullptr);
  btnDiscard->user_data = this;
  lv_obj_set_size(btnDiscard, 106, 56);
  lv_obj_set_pos(btnDiscard, 10, 174);
  lv_obj_set_style_local_radius(btnDiscard, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, 10);
  lv_obj_set_style_local_bg_color(btnDiscard, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_MAKE(0x60, 0x20, 0x20));
  lv_obj_set_event_cb(btnDiscard, CalBtnEventHandler);
  lv_obj_t* discLbl = lv_label_create(btnDiscard, nullptr);
  lv_label_set_text_static(discLbl, "Discard");

  btnSave = lv_btn_create(lv_scr_act(), nullptr);
  btnSave->user_data = this;
  lv_obj_set_size(btnSave, 106, 56);
  lv_obj_set_pos(btnSave, 124, 174);
  lv_obj_set_style_local_radius(btnSave, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, 10);
  lv_obj_set_style_local_bg_color(btnSave, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, Colors::green);
  lv_obj_set_event_cb(btnSave, CalBtnEventHandler);
  labelSave = lv_label_create(btnSave, nullptr);
  lv_label_set_text_static(labelSave, "Save");
}

void HeartRateCal::BuildDoneUI() {
  lv_obj_clean(lv_scr_act());
  btnPreset = btnStart = btnClear = btnCancel = btnMinus10 = btnMinus1 = btnPlus1 = btnPlus10 = btnDiscard = btnSave = btnNewRun = nullptr;
  labelPreset = labelClear = labelSavedInfo = labelCountdown = labelLiveStats = labelBeats = labelSave = nullptr;
  uiState = UiState::Done;

  lv_obj_t* title = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_color(title, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, writeFailed ? LV_COLOR_RED : Colors::highlight);
  lv_label_set_text_static(title, writeFailed ? "Save failed!" : "Saved!");
  lv_obj_align(title, nullptr, LV_ALIGN_IN_TOP_MID, 0, 10);

  lv_obj_t* summary = lv_label_create(lv_scr_act(), nullptr);
  lv_label_set_align(summary, LV_LABEL_ALIGN_CENTER);
  lv_obj_set_style_local_text_color(summary, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, LV_COLOR_WHITE);

  if (writeFailed) {
    lv_label_set_text_static(summary, "LittleFS error.\nTry clearing old\nruns and retry.");
  } else {
    const uint8_t stockAvg =
      (stockBpmCount > 0) ? static_cast<uint8_t>((stockBpmSum + (stockBpmCount / 2U)) / stockBpmCount) : 0;
    if (stockAvg > 0) {
      lv_label_set_text_fmt(summary,
                            "%s\nManual: %u BPM\nAlgo: %u BPM\nN:%lu Drop:%lu",
                            lastSavedName,
                            static_cast<unsigned>(manualBeats),
                            static_cast<unsigned>(stockAvg),
                            static_cast<unsigned long>(sampleCount),
                            static_cast<unsigned long>(lastSavedDropped));
    } else {
      lv_label_set_text_fmt(summary,
                            "%s\nManual: %u BPM\nAlgo: ---\nN:%lu Drop:%lu",
                            lastSavedName,
                            static_cast<unsigned>(manualBeats),
                            static_cast<unsigned long>(sampleCount),
                            static_cast<unsigned long>(lastSavedDropped));
    }
  }
  lv_obj_align(summary, nullptr, LV_ALIGN_CENTER, 0, -14);

  btnNewRun = lv_btn_create(lv_scr_act(), nullptr);
  btnNewRun->user_data = this;
  lv_obj_set_size(btnNewRun, 210, 56);
  lv_obj_set_style_local_radius(btnNewRun, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, 12);
  lv_obj_set_style_local_bg_color(btnNewRun, LV_BTN_PART_MAIN, LV_STATE_DEFAULT, Colors::blue);
  lv_obj_set_event_cb(btnNewRun, CalBtnEventHandler);
  lv_obj_align(btnNewRun, nullptr, LV_ALIGN_IN_BOTTOM_MID, 0, -10);

  lv_obj_t* newLbl = lv_label_create(btnNewRun, nullptr);
  lv_label_set_text_static(newLbl, "New Run");
}

void HeartRateCal::UpdateBeatCountLabel() {
  if (labelBeats != nullptr) {
    lv_label_set_text_fmt(labelBeats, "%u", static_cast<unsigned>(manualBeats));
  }
}

bool HeartRateCal::StartRecording() {
  AbortRecording();
  filesystem.DirCreate(CalDirPath);
  filesystem.FileDelete(TempFilePath);

  if (filesystem.FileOpen(&file, TempFilePath, LFS_O_RDWR | LFS_O_CREAT | LFS_O_TRUNC) != 0) {
    writeFailed = true;
    return false;
  }
  fileOpen = true;
  hasTempFile = true;
  writeFailed = false;

  Controllers::HrCalFileHeader placeholder {};
  if (filesystem.FileWrite(&file, reinterpret_cast<const uint8_t*>(&placeholder), sizeof(placeholder)) !=
      static_cast<int>(sizeof(placeholder))) {
    writeFailed = true;
    AbortRecording();
    return false;
  }

  sampleCount = 0;
  lastSampleDtMs = 0;
  stockBpmSum = 0;
  stockBpmCount = 0;
  stockBpmLast = 0;
  lastHrs = 0;
  lastAls = 0;
  writeBufCount = 0;
  lastSavedDropped = 0;
  recordStartTick = xTaskGetTickCount();
  startUnixTime = static_cast<uint32_t>(
    std::chrono::duration_cast<std::chrono::seconds>(dateTimeController.CurrentDateTime().time_since_epoch()).count());

  wakeLock.Lock();
  heartRateController.StartCalibration(presetId);
  motorController.RunForDuration(40);
  return true;
}

void HeartRateCal::DrainSamples(bool flushAll) {
  Controllers::HrCalSample s {};
  while (heartRateController.PopCalSample(s)) {
    lastHrs = s.hrs;
    lastAls = s.als;
    lastSampleDtMs = s.dtMs;
    stockBpmLast = s.stockBpm;
    if (s.stockBpm > 0) {
      stockBpmSum += s.stockBpm;
      stockBpmCount++;
    }

    writeBuf[writeBufCount++] = s;
    sampleCount++;
    if (writeBufCount >= WriteChunkSamples) {
      if (fileOpen && !writeFailed) {
        const uint32_t bytes = static_cast<uint32_t>(writeBufCount * sizeof(Controllers::HrCalSample));
        if (filesystem.FileWrite(&file, reinterpret_cast<const uint8_t*>(writeBuf), bytes) != static_cast<int>(bytes)) {
          writeFailed = true;
        }
      }
      writeBufCount = 0;
    }
  }

  if (flushAll && writeBufCount > 0) {
    if (fileOpen && !writeFailed) {
      const uint32_t bytes = static_cast<uint32_t>(writeBufCount * sizeof(Controllers::HrCalSample));
      if (filesystem.FileWrite(&file, reinterpret_cast<const uint8_t*>(writeBuf), bytes) != static_cast<int>(bytes)) {
        writeFailed = true;
      }
    }
    writeBufCount = 0;
  }
}

void HeartRateCal::FinishRecording() {
  heartRateController.StopCalibration();
  DrainSamples(true);
  lastSavedDropped = heartRateController.CalDroppedSamples();
  if (fileOpen) {
    if (filesystem.FileClose(&file) != 0) {
      writeFailed = true;
    }
    fileOpen = false;
  }
  motorController.RunForDuration(200);
}

void HeartRateCal::AbortRecording() {
  if (heartRateController.IsCalibrating()) {
    heartRateController.StopCalibration();
  }
  Controllers::HrCalSample discard {};
  while (heartRateController.PopCalSample(discard)) {
  }
  writeBufCount = 0;
  if (fileOpen) {
    filesystem.FileClose(&file);
    fileOpen = false;
  }
  if (hasTempFile) {
    filesystem.FileDelete(TempFilePath);
    hasTempFile = false;
  }
}

bool HeartRateCal::SaveRecording() {
  if (!hasTempFile || writeFailed) {
    AbortRecording();
    return false;
  }

  const auto& preset = Controllers::HrCalPresets[presetId];
  Controllers::HrCalFileHeader header {};
  header.magic[0] = 'H';
  header.magic[1] = 'R';
  header.magic[2] = 'C';
  header.magic[3] = 'L';
  header.version = 1;
  header.headerSize = sizeof(Controllers::HrCalFileHeader);
  header.unixTime = startUnixTime;
  header.durationSec = static_cast<uint16_t>(RecordingDurationMs / 1000U);
  header.samplePeriodMs = preset.samplePeriodMs;
  header.presetId = presetId;
  header.regEnable = static_cast<uint8_t>(preset.enableReg | 0x80U);
  header.regPDriver = preset.pDriverReg;
  header.regRes = preset.resReg;
  header.regHgain = preset.hgainReg;
  header.manualBeats = manualBeats;
  header.stockBpmLast = stockBpmLast;
  header.stockBpmAvg =
    (stockBpmCount > 0) ? static_cast<uint8_t>((stockBpmSum + (stockBpmCount / 2U)) / stockBpmCount) : 0;
  header.sampleCount = sampleCount;
  header.droppedSamples = lastSavedDropped;
  header.actualDurationMs = lastSampleDtMs;

  if (fileOpen) {
    filesystem.FileClose(&file);
    fileOpen = false;
  }
  file = {};
  if (filesystem.FileOpen(&file, TempFilePath, LFS_O_RDWR) != 0) {
    writeFailed = true;
    AbortRecording();
    return false;
  }
  fileOpen = true;
  bool ok = (filesystem.FileSeek(&file, 0) == 0) &&
            (filesystem.FileWrite(&file, reinterpret_cast<const uint8_t*>(&header), sizeof(header)) ==
             static_cast<int>(sizeof(header)));
  if (filesystem.FileClose(&file) != 0) {
    ok = false;
  }
  fileOpen = false;
  if (!ok) {
    writeFailed = true;
    AbortRecording();
    return false;
  }

  char finalPath[32] {};
  lfs_info info {};
  uint16_t idx = 1;
  for (; idx <= 999; ++idx) {
    std::snprintf(lastSavedName, sizeof(lastSavedName), "r%03u.bin", static_cast<unsigned>(idx));
    std::snprintf(finalPath, sizeof(finalPath), "%s/%s", CalDirPath, lastSavedName);
    if (filesystem.Stat(finalPath, &info) != 0) {
      break;
    }
  }
  if (idx > 999 || filesystem.Rename(TempFilePath, finalPath) != 0) {
    writeFailed = true;
    AbortRecording();
    return false;
  }

  hasTempFile = false;
  savedRunsCount = CountSavedRuns();
  wakeLock.Release();
  motorController.RunForDuration(40);
  return true;
}

uint16_t HeartRateCal::CountSavedRuns() {
  uint16_t count = 0;
  lfs_dir_t dir {};
  if (filesystem.DirOpen(CalDirPath, &dir) == 0) {
    lfs_info info {};
    while (filesystem.DirRead(&dir, &info) > 0) {
      if (info.type == LFS_TYPE_REG && IsRunFileName(info.name)) {
        count++;
      }
    }
    filesystem.DirClose(&dir);
  }
  return count;
}

void HeartRateCal::ClearSavedRuns() {
  while (true) {
    char targetPath[64] {};
    bool found = false;
    lfs_dir_t dir {};
    if (filesystem.DirOpen(CalDirPath, &dir) == 0) {
      lfs_info info {};
      while (filesystem.DirRead(&dir, &info) > 0) {
        if (info.type == LFS_TYPE_REG && IsRunFileName(info.name)) {
          std::snprintf(targetPath, sizeof(targetPath), "%s/%s", CalDirPath, info.name);
          found = true;
          break;
        }
      }
      filesystem.DirClose(&dir);
    }
    if (!found) {
      break;
    }
    if (filesystem.FileDelete(targetPath) != 0) {
      break;
    }
  }
  savedRunsCount = CountSavedRuns();
}

void HeartRateCal::Refresh() {
  if (pendingSave) {
    pendingSave = false;
    SaveRecording();
    BuildDoneUI();
    return;
  }

  if (pendingClear) {
    pendingClear = false;
    ClearSavedRuns();
    BuildReadyUI();
    return;
  }

  if (hasPendingTransition) {
    hasPendingTransition = false;
    switch (pendingState) {
      case UiState::Ready:
        BuildReadyUI();
        break;
      case UiState::Recording:
        BuildRecordingUI();
        break;
      case UiState::EnterBeats:
        BuildEnterBeatsUI();
        break;
      case UiState::Done:
        BuildDoneUI();
        break;
    }
    return;
  }

  if (uiState != UiState::Recording) {
    return;
  }

  DrainSamples(false);

  const uint32_t elapsedMs =
    static_cast<uint32_t>((static_cast<uint64_t>(xTaskGetTickCount() - recordStartTick) * 1000ULL) / configTICK_RATE_HZ);

  if (elapsedMs >= RecordingDurationMs) {
    FinishRecording();
    TransitionTo(UiState::EnterBeats);
    return;
  }

  const int remainingSec = static_cast<int>((RecordingDurationMs - elapsedMs + 999U) / 1000U);
  if (remainingSec != lastShownSec && labelCountdown != nullptr) {
    lastShownSec = remainingSec;
    lv_label_set_text_fmt(labelCountdown, "%02d", remainingSec);
  }
  if (labelLiveStats != nullptr) {
    if (stockBpmLast > 0) {
      lv_label_set_text_fmt(labelLiveStats,
                            "H:%u A:%u HR:%u",
                            static_cast<unsigned>(lastHrs),
                            static_cast<unsigned>(lastAls),
                            static_cast<unsigned>(stockBpmLast));
    } else {
      lv_label_set_text_fmt(labelLiveStats,
                            "H:%u A:%u HR:--",
                            static_cast<unsigned>(lastHrs),
                            static_cast<unsigned>(lastAls));
    }
  }
}

void HeartRateCal::OnButtonEvent(lv_obj_t* obj, lv_event_t event) {
  if (hasPendingTransition || pendingSave || pendingClear) {
    return;
  }

  if (uiState == UiState::EnterBeats &&
      (event == LV_EVENT_SHORT_CLICKED || event == LV_EVENT_LONG_PRESSED_REPEAT)) {
    int delta = 0;
    if (obj == btnMinus10) {
      delta = -10;
    } else if (obj == btnMinus1) {
      delta = -1;
    } else if (obj == btnPlus1) {
      delta = 1;
    } else if (obj == btnPlus10) {
      delta = 10;
    }
    if (delta != 0) {
      manualBeats = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(manualBeats) + delta, 30, 220));
      UpdateBeatCountLabel();
      return;
    }
  }

  if (event != LV_EVENT_CLICKED) {
    return;
  }

  if (uiState == UiState::Ready) {
    if (obj == btnPreset) {
      presetId = static_cast<uint8_t>((presetId + 1U) % Controllers::NumHrCalPresets);
      if (labelPreset != nullptr) {
        lv_label_set_text_fmt(labelPreset, "%u:%s", static_cast<unsigned>(presetId + 1U), Controllers::HrCalPresets[presetId].label);
      }
    } else if (obj == btnStart) {
      if (StartRecording()) {
        TransitionTo(UiState::Recording);
      } else {
        TransitionTo(UiState::Done);
      }
    } else if (obj == btnClear) {
      if (!confirmClear) {
        confirmClear = true;
        if (labelClear != nullptr) {
          lv_label_set_text_static(labelClear, "Sure?");
        }
      } else {
        if (btnClear != nullptr) {
          lv_obj_set_click(btnClear, false);
        }
        if (labelClear != nullptr) {
          lv_label_set_text_static(labelClear, "...");
        }
        pendingClear = true;
      }
    }
  } else if (uiState == UiState::Recording) {
    if (obj == btnCancel) {
      AbortRecording();
      wakeLock.Release();
      TransitionTo(UiState::Ready);
    }
  } else if (uiState == UiState::EnterBeats) {
    if (obj == btnSave) {
      if (btnSave != nullptr) {
        lv_obj_set_click(btnSave, false);
      }
      if (btnDiscard != nullptr) {
        lv_obj_set_click(btnDiscard, false);
      }
      if (labelSave != nullptr) {
        lv_label_set_text_static(labelSave, "Saving..");
      }
      pendingSave = true;
    } else if (obj == btnDiscard) {
      AbortRecording();
      wakeLock.Release();
      TransitionTo(UiState::Ready);
    }
  } else if (uiState == UiState::Done) {
    if (obj == btnNewRun) {
      savedRunsCount = CountSavedRuns();
      TransitionTo(UiState::Ready);
    }
  }
}
