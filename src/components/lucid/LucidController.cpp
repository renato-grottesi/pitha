#include "components/lucid/LucidController.h"
#include "components/alarm/AlarmController.h"
#include "components/ble/HomeAssistantService.h"
#include "components/breathe/BreatheController.h"
#include "components/calendar/CalendarController.h"
#include "components/datetime/DateTimeController.h"
#include "components/fs/FS.h"
#include "components/heartrate/HeartRateController.h"
#include "components/motion/MotionController.h"
#include "components/motor/MotorController.h"
#include "components/settings/Settings.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace Pinetime::Controllers;

static_assert(sizeof(LucidController::StorageHeader) == 72, "Lucid StorageHeader size must stay stable");
static_assert(sizeof(LucidController::NightRecord) == 24, "Lucid NightRecord size must stay stable");
static_assert(sizeof(LucidController::TimelineSample) == 4, "Lucid TimelineSample size must stay 4 bytes");
static_assert(sizeof(LucidController) <= 600, "LucidController must stay lean in static RAM");

namespace {
  constexpr const char* kHeaderPath = "/lucid.dat";
  constexpr const char* kHistPath = "/lucid_hist.dat";
  constexpr const char* kTimelineDir = "/lucid";

  constexpr uint32_t kHeaderMagic = 0x4C554331u;   // "LUC1"
  constexpr uint32_t kHistMagic = 0x4C554348u;     // "LUCH"
  constexpr uint32_t kTimelineMagic = 0x4C554354u; // "LUCT"
  constexpr uint16_t kFormatVersion = 1;

  constexpr uint32_t kOneMinuteMs = 60000U;
  constexpr uint32_t kHrBurstMs = 30000U;
  constexpr uint32_t kEarlyHrIntervalMin = 20U;
  constexpr uint32_t kRemHrIntervalMin = 4U; // ~3.5-4 min during late REM window
  constexpr uint16_t kAtoniaStillMin = 15U;
  constexpr uint8_t kStillMotionScoreMax = 3U;
  constexpr uint8_t kAwakeMotionScoreMin = 40U;
  constexpr uint32_t kAwakeStepsPerMin = 15U;
  constexpr uint32_t kAbortMotionDelta = 256U;
  constexpr uint16_t kAwakeMinSleepMinutes = 180U;

  // Rhythm: tap - taaaaaaaap - tap - tapadap!
  constexpr uint16_t kCueGapsMs[4] = {110U, 120U, 110U, 70U};

  constexpr uint8_t kSavedUiHaptics = 1U << 0;
  constexpr uint8_t kSavedRaiseWrist = 1U << 1;
  constexpr uint8_t kSavedBrightnessShift = 2U;
  constexpr uint8_t kSavedBrightnessMask = 0x03U << kSavedBrightnessShift;
  constexpr uint8_t kSavedBrightnessValid = 1U << 4;

  uint8_t EncodeBrightness(BrightnessController::Levels level) {
    switch (level) {
      case BrightnessController::Levels::Low:
        return 0U;
      case BrightnessController::Levels::Medium:
        return 1U;
      default:
        return 2U;
    }
  }

  BrightnessController::Levels DecodeBrightness(uint8_t bits) {
    switch (bits) {
      case 0U:
        return BrightnessController::Levels::Low;
      case 1U:
        return BrightnessController::Levels::Medium;
      default:
        return BrightnessController::Levels::High;
    }
  }

  struct HistFileHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t writeIdx;
    uint16_t count;
    uint16_t reserved;
  };
  static_assert(sizeof(HistFileHeader) == 12, "HistFileHeader must stay 12 bytes");

  struct TimelineFileHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t sampleCount;
    uint32_t nightId;
    uint32_t epochDay;
  };
  static_assert(sizeof(TimelineFileHeader) == 16, "TimelineFileHeader must stay 16 bytes");

  uint32_t FnvChecksum(const void* data, size_t len) {
    uint32_t h = 2166136261u;
    const auto* b = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < len; ++i) {
      h ^= b[i];
      h *= 16777619u;
    }
    return h;
  }

  void FormatTimelinePath(char out[24], uint16_t slot) {
    std::snprintf(out, 24, "%s/n%02u.bin", kTimelineDir, static_cast<unsigned>(slot % LucidController::kMaxHistoryDays));
  }
}

LucidController::LucidController(void* timerData,
                                 TimerCallbackFunction_t timerCb,
                                 HeartRateController& heartRateController,
                                 BreatheController& breatheController,
                                 MotionController& motionController,
                                 DateTime& dateTimeController,
                                 Settings& settingsController,
                                 FS& filesystem)
  : heartRateController {heartRateController},
    breatheController {breatheController},
    motionController {motionController},
    dateTimeController {dateTimeController},
    settingsController {settingsController},
    filesystem {filesystem} {
  timer = xTimerCreate("lucid", pdMS_TO_TICKS(kOneMinuteMs), pdFALSE, timerData, timerCb);
}

void LucidController::Init() {
  LoadHeader();
  storageInitialized = true;
  rngState ^= static_cast<uint32_t>(xTaskGetTickCount()) * 2654435761u;
  if (rngState == 0) {
    rngState = 0x1D5EED99u;
  }

  const uint32_t today = CurrentEpochDay();
  if (today != 0) {
    EnsureDayRollover(today);
    PruneOldNights(today);
  }

  if (header.isSleeping != 0) {
    // Re-apply quiet mode in RAM after an overnight reboot without overwriting saved Settings on flash.
    settingsController.SetNotificationStatus(Settings::Notification::Sleep);
    settingsController.SetChimeOption(Settings::ChimesOption::None);
    settingsController.SetUiHapticsEnabled(false);
    settingsController.setWakeUpMode(Settings::WakeUpMode::RaiseWrist, false);
    settingsController.SetBrightness(BrightnessController::Levels::Low);

    const uint32_t nowUnix = CurrentUnix();
    if (header.sleepStartUnix != 0 && nowUnix > header.sleepStartUnix) {
      sleepMinutes = static_cast<uint16_t>(std::min<uint32_t>((nowUnix - header.sleepStartUnix) / 60U, 1440U));
    }
    prevMinuteSteps = motionController.NbSteps();
    motionController.TakeSleepMotion();
    lastSleepStepTick = xTaskGetTickCount();
    ScheduleNextTick(kOneMinuteMs);
  } else if (header.pendingOutcome != 0) {
    lastSummary.nightId = header.lastSavedNightId;
    lastSummary.sleepMinutes = header.lastSleepMinutes;
    lastSummary.deepMinHr = header.deepMinHr;
    lastSummary.avgHr = (header.hrCount > 0) ? static_cast<uint8_t>(header.hrSum / header.hrCount) : 0;
    lastSummary.maxHr = header.maxHr;
    lastSummary.cuesFired = header.cuesFired;
    lastSummary.hrSpikeCount = header.hrSpikeCount;
    lastSummary.hrDipCount = header.hrDipCount;
    lastSummary.pulseMsUsed = header.nightPulseMs;
    pendingPrompt = Prompt::MorningSummary;
  } else if (header.dayEnabled != 0) {
    ScheduleNextDayCue();
  }
}

uint32_t LucidController::NextRand() {
  uint32_t x = rngState;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rngState = x;
  return x;
}

uint32_t LucidController::CurrentUnix() const {
  return static_cast<uint32_t>(
    std::chrono::duration_cast<std::chrono::seconds>(dateTimeController.CurrentDateTime().time_since_epoch()).count());
}

uint32_t LucidController::CurrentEpochDay() const {
  return BreatheController::DaysFromCivil(dateTimeController.Year(),
                                          static_cast<uint32_t>(dateTimeController.Month()),
                                          dateTimeController.Day());
}

void LucidController::SetServices(const AlarmController* alarm, HomeAssistantService* ha) {
  alarmController = alarm;
  haService = ha;
}

uint16_t LucidController::MinutesToNextAlarm() const {
  if (alarmController == nullptr || !alarmController->IsEnabled() || alarmController->IsAlerting() ||
      dateTimeController.Year() < 2024) {
    return 0xFFFFu;
  }
  const uint32_t nowMin = static_cast<uint32_t>(dateTimeController.Hours()) * 60U + dateTimeController.Minutes();
  const uint32_t almMin = static_cast<uint32_t>(alarmController->Hours()) * 60U + alarmController->Minutes();
  uint32_t dayOffset = (almMin > nowMin) ? 0U : 1U;
  if (alarmController->Recurrence() == AlarmController::RecurType::Weekdays) {
    const uint8_t dow = CalendarController::DayOfWeekMon0(CurrentEpochDay() + dayOffset);
    if (dow == 5U) {
      dayOffset += 2U;
    } else if (dow == 6U) {
      dayOffset += 1U;
    }
  }
  const uint32_t diff = dayOffset * 1440U + almMin - nowMin;
  return static_cast<uint16_t>(std::min<uint32_t>(diff, 0xFFFEu));
}

void LucidController::NotifyPreAlarmRemDoneIfDue() {
  if (preAlarmLightSent || sleepMinutes < kAwakeMinSleepMinutes || haService == nullptr) {
    return;
  }
  const uint16_t minsToAlm = MinutesToNextAlarm();
  if (minsToAlm >= 1U && minsToAlm <= 45U) {
    preAlarmLightSent = true;
    haService->SendLucidEvent(HomeAssistantService::LucidEvent::PreAlarmRemDone);
  }
}

void LucidController::LoadHeader() {
  lfs_file_t f;
  if (filesystem.FileOpen(&f, kHeaderPath, LFS_O_RDONLY) != LFS_ERR_OK) {
    return;
  }
  StorageHeader tmp {};
  const int n = filesystem.FileRead(&f, reinterpret_cast<uint8_t*>(&tmp), sizeof(tmp));
  filesystem.FileClose(&f);
  if (n != static_cast<int>(sizeof(tmp)) || tmp.magic != kHeaderMagic || tmp.version != kFormatVersion) {
    return;
  }
  if (tmp.checksum != FnvChecksum(&tmp, offsetof(StorageHeader, checksum))) {
    return;
  }
  if (tmp.nightPulseMs < kMinNightPulseMs) {
    tmp.nightPulseMs = kDefaultNightPulseMs;
  } else if (tmp.nightPulseMs > kMaxNightPulseMs) {
    tmp.nightPulseMs = kMaxNightPulseMs;
  }
  header = tmp;
}

void LucidController::SaveHeader() {
  header.magic = kHeaderMagic;
  header.version = kFormatVersion;
  header.checksum = FnvChecksum(&header, offsetof(StorageHeader, checksum));
  lfs_file_t f;
  if (filesystem.FileOpen(&f, kHeaderPath, LFS_O_RDWR | LFS_O_CREAT | LFS_O_TRUNC) != LFS_ERR_OK) {
    return;
  }
  filesystem.FileWrite(&f, reinterpret_cast<const uint8_t*>(&header), sizeof(header));
  filesystem.FileClose(&f);
  pendingSaveFlags &= static_cast<uint8_t>(~kSaveHeader);
}

void LucidController::WriteNightAndTimeline(const NightRecord& rec, uint16_t slot) {
  filesystem.DirCreate(kTimelineDir);

  HistFileHeader hh {};
  lfs_file_t hf;
  if (filesystem.FileOpen(&hf, kHistPath, LFS_O_RDWR | LFS_O_CREAT) == LFS_ERR_OK) {
    const int n = filesystem.FileRead(&hf, reinterpret_cast<uint8_t*>(&hh), sizeof(hh));
    if (n != static_cast<int>(sizeof(hh)) || hh.magic != kHistMagic || hh.version != kFormatVersion) {
      hh = {kHistMagic, kFormatVersion, 0, 0, 0};
      // Zero-initialize slots cheaply by writing header; future writes populate slots sequentially
    }
    const uint32_t offset = static_cast<uint32_t>(sizeof(HistFileHeader) + (slot % kMaxHistoryDays) * sizeof(NightRecord));
    filesystem.FileSeek(&hf, offset);
    filesystem.FileWrite(&hf, reinterpret_cast<const uint8_t*>(&rec), sizeof(rec));

    hh.writeIdx = static_cast<uint16_t>((slot + 1U) % kMaxHistoryDays);
    if (hh.count < kMaxHistoryDays) {
      hh.count++;
    }
    filesystem.FileSeek(&hf, 0);
    filesystem.FileWrite(&hf, reinterpret_cast<const uint8_t*>(&hh), sizeof(hh));
    filesystem.FileClose(&hf);
  }

  char path[24];
  FormatTimelinePath(path, slot);
  lfs_file_t tf;
  if (filesystem.FileOpen(&tf, path, LFS_O_RDWR | LFS_O_CREAT | LFS_O_TRUNC) == LFS_ERR_OK) {
    TimelineFileHeader th {kTimelineMagic, kFormatVersion, rec.sampleCount, rec.nightId, rec.epochDay};
    filesystem.FileWrite(&tf, reinterpret_cast<const uint8_t*>(&th), sizeof(th));
    if (rec.sampleCount > 0) {
      filesystem.FileWrite(&tf,
                           reinterpret_cast<const uint8_t*>(nightSamples.data()),
                           static_cast<uint32_t>(rec.sampleCount) * sizeof(TimelineSample));
    }
    filesystem.FileClose(&tf);
  }
  pendingSaveFlags &= static_cast<uint8_t>(~kSaveNight);
}

void LucidController::UpdateOutcomeInHistory(uint32_t nightId, uint16_t slot, Outcome outcome, int16_t conditions) {
  lfs_file_t hf;
  if (filesystem.FileOpen(&hf, kHistPath, LFS_O_RDWR) != LFS_ERR_OK) {
    return;
  }
  const uint32_t offset = static_cast<uint32_t>(sizeof(HistFileHeader) + (slot % kMaxHistoryDays) * sizeof(NightRecord));
  NightRecord rec {};
  filesystem.FileSeek(&hf, offset);
  const int n = filesystem.FileRead(&hf, reinterpret_cast<uint8_t*>(&rec), sizeof(rec));
  if (n == static_cast<int>(sizeof(rec)) && rec.nightId == nightId) {
    if (conditions >= 0) {
      rec.conditions = static_cast<uint8_t>(conditions);
    } else {
      rec.outcome = static_cast<uint8_t>(outcome);
      rec.pulseMsUsed = header.nightPulseMs;
    }
    filesystem.FileSeek(&hf, offset);
    filesystem.FileWrite(&hf, reinterpret_cast<const uint8_t*>(&rec), sizeof(rec));
  }
  filesystem.FileClose(&hf);
}

void LucidController::PruneOldNights(uint32_t todayDay) {
  if (todayDay <= kMaxHistoryDays) {
    return;
  }
  const uint32_t cutoffDay = todayDay - kMaxHistoryDays;
  lfs_file_t hf;
  if (filesystem.FileOpen(&hf, kHistPath, LFS_O_RDWR) != LFS_ERR_OK) {
    return;
  }
  HistFileHeader hh {};
  if (filesystem.FileRead(&hf, reinterpret_cast<uint8_t*>(&hh), sizeof(hh)) == static_cast<int>(sizeof(hh)) &&
      hh.magic == kHistMagic && hh.version == kFormatVersion) {
    for (uint16_t slot = 0; slot < kMaxHistoryDays; ++slot) {
      const uint32_t offset = static_cast<uint32_t>(sizeof(HistFileHeader) + slot * sizeof(NightRecord));
      NightRecord rec {};
      filesystem.FileSeek(&hf, offset);
      if (filesystem.FileRead(&hf, reinterpret_cast<uint8_t*>(&rec), sizeof(rec)) != static_cast<int>(sizeof(rec))) {
        break;
      }
      if (rec.nightId != 0 && rec.epochDay != 0 && rec.epochDay < cutoffDay) {
        NightRecord empty {};
        filesystem.FileSeek(&hf, offset);
        filesystem.FileWrite(&hf, reinterpret_cast<const uint8_t*>(&empty), sizeof(empty));
        char path[24];
        FormatTimelinePath(path, slot);
        filesystem.FileDelete(path);
      }
    }
  }
  filesystem.FileClose(&hf);
  pendingSaveFlags &= static_cast<uint8_t>(~kSavePrune);
}

size_t LucidController::LoadRecentNights(NightRecord* outBuf, size_t maxCount, int8_t* outDvPct) {
  if (outBuf == nullptr || maxCount == 0 || !storageInitialized) {
    return 0;
  }
  lfs_file_t hf;
  if (filesystem.FileOpen(&hf, kHistPath, LFS_O_RDONLY) != LFS_ERR_OK) {
    return 0;
  }
  HistFileHeader hh {};
  if (filesystem.FileRead(&hf, reinterpret_cast<uint8_t*>(&hh), sizeof(hh)) != static_cast<int>(sizeof(hh)) ||
      hh.magic != kHistMagic || hh.version != kFormatVersion || hh.count == 0) {
    filesystem.FileClose(&hf);
    return 0;
  }
  const uint32_t today = CurrentEpochDay();
  const uint32_t cutoff = (today > kMaxHistoryDays) ? (today - kMaxHistoryDays) : 0;
  size_t found = 0;
  uint32_t totalAvgSum = 0;
  uint16_t totalAvgCount = 0;
  for (uint16_t i = 0; i < kMaxHistoryDays; ++i) {
    if (outDvPct == nullptr && found >= maxCount) {
      break;
    }
    const uint16_t slot = static_cast<uint16_t>((hh.writeIdx + kMaxHistoryDays - 1U - i) % kMaxHistoryDays);
    const uint32_t offset = static_cast<uint32_t>(sizeof(HistFileHeader) + slot * sizeof(NightRecord));
    NightRecord rec {};
    filesystem.FileSeek(&hf, offset);
    if (filesystem.FileRead(&hf, reinterpret_cast<uint8_t*>(&rec), sizeof(rec)) != static_cast<int>(sizeof(rec))) {
      continue;
    }
    if (rec.nightId == 0) {
      continue;
    }
    if (cutoff != 0 && rec.epochDay != 0 && rec.epochDay < cutoff) {
      continue;
    }
    if (rec.avgHr > 0) {
      totalAvgSum += rec.avgHr;
      totalAvgCount++;
    }
    if (found < maxCount) {
      outBuf[found++] = rec;
    }
  }
  filesystem.FileClose(&hf);

  if (outDvPct != nullptr) {
    uint32_t priorSum = totalAvgSum;
    uint16_t priorCount = totalAvgCount;
    for (size_t i = 0; i < found; ++i) {
      const uint8_t curAvg = outBuf[i].avgHr;
      if (curAvg > 0 && priorCount > 0) {
        priorSum -= curAvg;
        priorCount--;
        if (priorCount > 0 && priorSum > 0) {
          const int32_t diff = static_cast<int32_t>(curAvg) * priorCount - static_cast<int32_t>(priorSum);
          const int32_t half = static_cast<int32_t>(priorSum / 2U);
          const int32_t pct = (diff * 100 + (diff >= 0 ? half : -half)) / static_cast<int32_t>(priorSum);
          outDvPct[i] = static_cast<int8_t>(std::clamp<int32_t>(pct, -99, 99));
        } else {
          outDvPct[i] = -128;
        }
      } else {
        outDvPct[i] = -128;
      }
    }
  }
  return found;
}

void LucidController::FlushPendingSave() {
  if (!storageInitialized || pendingSaveFlags == 0) {
    return;
  }
  if ((pendingSaveFlags & kSaveNight) != 0) {
    WriteNightAndTimeline(pendingNightRecord, pendingNightSlot);
  }
  if ((pendingSaveFlags & kSavePrune) != 0) {
    const uint32_t today = CurrentEpochDay();
    if (today != 0) {
      PruneOldNights(today);
    } else {
      pendingSaveFlags &= static_cast<uint8_t>(~kSavePrune);
    }
  }
  if ((pendingSaveFlags & kSaveHeader) != 0) {
    SaveHeader();
  }
}

void LucidController::EnsureDayRollover(uint32_t todayDay) {
  if (todayDay == 0 || header.lastDayResetDay == todayDay) {
    return;
  }
  header.lastDayResetDay = todayDay;
  header.dayChecksToday = 0;
  pendingSaveFlags |= kSaveHeader;
}

uint16_t LucidController::GetEffectiveStreak() const {
  const uint32_t today = CurrentEpochDay();
  if (today == 0 || header.lastCheckDay == 0) {
    return header.checkStreak;
  }
  if (today == header.lastCheckDay || today == header.lastCheckDay + 1U) {
    return header.checkStreak;
  }
  return 0;
}

uint16_t LucidController::GetSleepMinutes() const {
  if (header.isSleeping == 0) {
    return lastSummary.sleepMinutes;
  }
  const uint32_t nowUnix = CurrentUnix();
  if (header.sleepStartUnix != 0 && nowUnix >= header.sleepStartUnix) {
    return static_cast<uint16_t>(std::min<uint32_t>((nowUnix - header.sleepStartUnix) / 60U, 1440U));
  }
  return sleepMinutes;
}

void LucidController::ScheduleNextTickTicks(TickType_t ticks) {
  if (timer == nullptr) {
    return;
  }
  const TickType_t minTicks = pdMS_TO_TICKS(20U);
  xTimerStop(timer, 0);
  xTimerChangePeriod(timer, std::max<TickType_t>(ticks, minTicks), 0);
  xTimerStart(timer, 0);
}

void LucidController::ScheduleNextTick(uint32_t delayMs) {
  const uint32_t clampedMs = std::max<uint32_t>(delayMs, 20U);
  // Avoid uint32_t overflow in pdMS_TO_TICKS(ms) when ms >= 4,194,304 (~69.9 min at 1024 Hz).
  const TickType_t ticks = static_cast<TickType_t>((static_cast<uint64_t>(clampedMs) * configTICK_RATE_HZ) / 1000ULL);
  ScheduleNextTickTicks(ticks);
}

void LucidController::ScheduleNextDayCue() {
  if (header.dayEnabled == 0 || header.isSleeping != 0) {
    nextDayCueTick = 0;
    return;
  }
  const uint8_t hour = dateTimeController.Hours();
  const uint8_t minute = dateTimeController.Minutes();
  uint32_t delayMin = 45U + (NextRand() % 66U); // 45..110 min

  if (hour < header.dayStartHour) {
    const uint32_t minsUntilStart = static_cast<uint32_t>(header.dayStartHour - hour) * 60U - minute;
    delayMin = minsUntilStart + 5U + (NextRand() % 20U);
  } else if (hour >= header.dayEndHour || (hour * 60U + minute + delayMin) >= static_cast<uint32_t>(header.dayEndHour) * 60U) {
    const uint32_t minsUntilMidnight = 1440U - (static_cast<uint32_t>(hour) * 60U + minute);
    delayMin = minsUntilMidnight + static_cast<uint32_t>(header.dayStartHour) * 60U + 5U + (NextRand() % 20U);
  }

  // Exact tick computation: max delayMin is ~1440 (24 h) => ~88.5M ticks at 1024 Hz (well below uint32_t max).
  const TickType_t delayTicks = static_cast<TickType_t>(delayMin * 60U * configTICK_RATE_HZ);
  nextDayCueTick = xTaskGetTickCount() + delayTicks;
  ScheduleNextTickTicks(delayTicks);
}

void LucidController::StartCue(CueKind kind, MotorController& motorController) {
  activeCue = kind;
  cueStep = 0;
  waitingForCueAck = false;
  cuePulseMs = (kind == CueKind::Day || kind == CueKind::TestDay) ? 28U : header.nightPulseMs;
  cueStartMotion = motionController.PeekSleepMotion();
  if ((kind == CueKind::NightRem || kind == CueKind::TestNight) && haService != nullptr && haService->IsBleConnected()) {
    // Closed-loop BLE sync: fire rem_cue to HA and start motor the instant HA's 0x09 blink-go ACK
    // arrives (with a 900 ms fallback timer so offline/cabin cues always vibrate even if BLE drops).
    waitingForCueAck = true;
    haService->SendLucidEvent(HomeAssistantService::LucidEvent::NightRemCue);
    ScheduleNextTick(900U);
    return;
  }
  AdvanceCueStep(motorController);
}

void LucidController::OnCueAck(MotorController& motorController) {
  if (!waitingForCueAck || activeCue == CueKind::None) {
    return;
  }
  waitingForCueAck = false;
  AdvanceCueStep(motorController);
}

void LucidController::AdvanceCueStep(MotorController& motorController) {
  if (activeCue == CueKind::None) {
    return;
  }

  if (cueStep == 0) {
    cueStartMotion = motionController.PeekSleepMotion();
  } else if (activeCue == CueKind::NightRem) {
    // Auto-abort night REM cue if wrist moves strongly during playback.
    if (motionController.PeekSleepMotion() - cueStartMotion >= kAbortMotionDelta) {
      activeCue = CueKind::None;
      cueAbortedThisNight = true;
      remCooldownMin = 30U;
      ScheduleNextTick(kOneMinuteMs);
      return;
    }
  }

  uint8_t dur = cuePulseMs;
  if (cueStep == 1) {
    // Long "taaaaaaaap" pulse
    dur = (activeCue == CueKind::Day || activeCue == CueKind::TestDay)
            ? 180U
            : static_cast<uint8_t>(std::clamp<int>(cuePulseMs * 5, 140, 240));
  } else if (cueStep >= 3 && (activeCue == CueKind::Day || activeCue == CueKind::TestDay)) {
    dur = 24U; // Crisp "tapadap!" ending
  }
  motorController.RunForDuration(dur);

  if (cueStep < 4) {
    const uint16_t gap = kCueGapsMs[cueStep];
    cueStep++;
    ScheduleNextTick(gap);
  } else {
    const CueKind finished = activeCue;
    activeCue = CueKind::None;
    if (finished == CueKind::Day) {
      ScheduleNextDayCue();
    } else if (header.isSleeping != 0) {
      ScheduleNextTick(kOneMinuteMs);
    } else if (finished == CueKind::TestDay || finished == CueKind::TestNight) {
      if (header.dayEnabled != 0) {
        ScheduleNextDayCue();
      }
    }
  }
}

void LucidController::BeginHrBurst() {
  if (hrBurstActive || breatheController.IsRunning()) {
    return;
  }
  burstHrSum.store(0, std::memory_order_relaxed);
  burstHrCount.store(0, std::memory_order_relaxed);
  burstHrMin.store(0xFFFFu, std::memory_order_relaxed);
  burstHrMax.store(0, std::memory_order_relaxed);
  burstAcceptSamples.store(true, std::memory_order_release);
  hrBurstActive = true;

  heartRateController.SetSampleCallback(&LucidController::OnHeartRateSampleThunk, this);
  heartRateController.SetKeepRunningWhileSleeping(true);
  heartRateController.Enable();
}

void LucidController::CancelActiveHrBurst() {
  if (!hrBurstActive) {
    return;
  }
  burstAcceptSamples.store(false, std::memory_order_release);
  hrBurstActive = false;
}

void LucidController::ReleaseHrBurst() {
  if (!hrBurstActive) {
    return;
  }
  burstAcceptSamples.store(false, std::memory_order_release);
  if (!breatheController.IsRunning()) {
    heartRateController.SetSampleCallback(nullptr, nullptr);
    heartRateController.SetKeepRunningWhileSleeping(false);
    heartRateController.Disable();
  }
  hrBurstActive = false;
}

void LucidController::OnHeartRateSampleThunk(void* ctx, uint16_t bpmTenth) {
  if (ctx != nullptr) {
    static_cast<LucidController*>(ctx)->OnHeartRateSample(bpmTenth);
  }
}

void LucidController::OnHeartRateSample(uint16_t bpmTenth) {
  if (!burstAcceptSamples.load(std::memory_order_acquire) || bpmTenth < 300U || bpmTenth > 2200U) {
    return;
  }
  const uint16_t bpm = static_cast<uint16_t>((bpmTenth + 5U) / 10U);
  burstHrSum.fetch_add(bpm, std::memory_order_relaxed);
  burstHrCount.fetch_add(1U, std::memory_order_relaxed);
  uint16_t curMin = burstHrMin.load(std::memory_order_relaxed);
  if (bpm < curMin) {
    burstHrMin.store(bpm, std::memory_order_relaxed);
  }
  uint16_t curMax = burstHrMax.load(std::memory_order_relaxed);
  if (bpm > curMax) {
    burstHrMax.store(bpm, std::memory_order_relaxed);
  }
}

void LucidController::AppendSample(uint16_t elapsedMin, uint8_t hrBpm, uint8_t motionScore, uint8_t flags) {
  if (sampleCount >= kMaxSamples) {
    return;
  }
  nightSamples[sampleCount++] = {
    static_cast<uint8_t>(std::min<uint16_t>(elapsedMin / 5U, 255U)),
    hrBpm,
    motionScore,
    flags,
  };
}

void LucidController::FinishHrBurst(uint16_t elapsedMin, uint8_t motionScore, MotorController& motorController) {
  const uint16_t cnt = burstHrCount.load(std::memory_order_relaxed);
  const uint32_t sum = burstHrSum.load(std::memory_order_relaxed);
  const uint16_t bMin = burstHrMin.load(std::memory_order_relaxed);
  const uint16_t bMax = burstHrMax.load(std::memory_order_relaxed);
  ReleaseHrBurst();

  if (cnt == 0) {
    AppendSample(elapsedMin, 0, motionScore, 0);
    return;
  }

  const uint8_t avgHr = static_cast<uint8_t>(sum / cnt);
  header.hrSum += avgHr;
  header.hrCount++;
  if (avgHr > header.maxHr) {
    header.maxHr = avgHr;
  }

  // Maintain sorted top-3 lowest sleeping HR values so one noisy dip doesn't skew baseline
  if (stillMinutes >= 2) {
    for (int i = 0; i < 3; ++i) {
      if (deepTop3[i] == 0 || avgHr < deepTop3[i]) {
        for (int j = 2; j > i; --j) {
          deepTop3[j] = deepTop3[j - 1];
        }
        deepTop3[i] = avgHr;
        break;
      }
    }
    const uint8_t baseCand = (deepTop3[1] != 0) ? deepTop3[1] : deepTop3[0];
    if (baseCand != 0) {
      header.deepMinHr = baseCand;
    }
  }

  uint8_t sFlags = 0;
  const uint8_t baseHr = header.deepMinHr;
  if (stillMinutes >= 2 && baseHr > 0) {
    if (avgHr >= baseHr + 18U || (bMax > bMin && static_cast<uint16_t>(bMax - bMin) >= 18U)) {
      header.hrSpikeCount++;
      sFlags |= kSampleHrSpike;
    }
    if ((baseHr > 8U && avgHr <= baseHr - 8U) || (prevBurstHr > 0 && std::abs(int(avgHr) - int(prevBurstHr)) >= 12)) {
      header.hrDipCount++;
      sFlags |= kSampleHrDip;
    }
  }

  // Track active REM phase (muscle atonia + autonomic HR elevation/variability)
  // so we can also detect post-REM completion right before an enabled watch alarm.
  const bool hrElevated = (baseHr > 0 && avgHr >= baseHr + 3U);
  const bool hrVariable = (prevBurstHr > 0 && std::abs(int(avgHr) - int(prevBurstHr)) >= 3);
  if (stillMinutes >= 10U && (hrElevated || hrVariable)) {
    inRemPhase = true;
  } else if (inRemPhase) {
    inRemPhase = false;
    NotifyPreAlarmRemDoneIfDue();
  }

  // Three-factor late-morning REM trigger (6.0 h+, atonia >= 15 min, autonomic HR shift)
  bool firedCue = false;
  if (elapsedMin >= kRemWindowStartMin && header.remEnabled != 0 && header.cuesFired < kMaxRemCuesPerNight && remCooldownMin == 0 &&
      stillMinutes >= kAtoniaStillMin && (hrElevated || hrVariable)) {
    header.cuesFired++;
    remCooldownMin = 30U;
    sFlags |= kSampleRemCue;
    firedCue = true;
  }

  prevBurstHr = avgHr;
  AppendSample(elapsedMin, avgHr, motionScore, sFlags);
  pendingSaveFlags |= kSaveHeader;

  if (firedCue) {
    StartCue(CueKind::NightRem, motorController);
  }
}

void LucidController::ToggleDayChecks(bool canAccessFlash) {
  header.dayEnabled = (header.dayEnabled == 0) ? 1 : 0;
  if (header.dayEnabled != 0 && header.isSleeping == 0) {
    ScheduleNextDayCue();
  } else if (header.isSleeping == 0 && activeCue == CueKind::None && timer != nullptr) {
    xTimerStop(timer, 0);
  }
  pendingSaveFlags |= kSaveHeader;
  if (canAccessFlash) {
    SaveHeader();
  }
}

void LucidController::ToggleRemCue(bool canAccessFlash) {
  header.remEnabled = (header.remEnabled == 0) ? 1 : 0;
  pendingSaveFlags |= kSaveHeader;
  if (canAccessFlash) {
    SaveHeader();
  }
}

void LucidController::StartSleep(MotorController& motorController, bool canAccessFlash) {
  if (header.isSleeping != 0) {
    return;
  }
  // Save user's normal alert/haptic preferences so WakeUp restores them cleanly.
  header.savedNotifStatus = static_cast<uint8_t>(settingsController.GetNotificationStatus());
  header.savedChimeOption = static_cast<uint8_t>(settingsController.GetChimeOption());
  const uint8_t savedBright = EncodeBrightness(settingsController.GetBrightness());
  header.savedFlags = static_cast<uint8_t>((settingsController.GetUiHapticsEnabled() ? kSavedUiHaptics : 0U) |
                                           (settingsController.isWakeUpModeOn(Settings::WakeUpMode::RaiseWrist) ? kSavedRaiseWrist : 0U) |
                                           ((savedBright << kSavedBrightnessShift) & kSavedBrightnessMask) | kSavedBrightnessValid);

  settingsController.SetNotificationStatus(Settings::Notification::Sleep);
  settingsController.SetChimeOption(Settings::ChimesOption::None);
  settingsController.SetUiHapticsEnabled(false);
  motorController.SetUiHapticsEnabled(false);
  settingsController.setWakeUpMode(Settings::WakeUpMode::RaiseWrist, false);
  settingsController.SetBrightness(BrightnessController::Levels::Low);

  header.isSleeping = 1;
  header.sleepStartEpochDay = CurrentEpochDay();
  header.sleepStartUnix = CurrentUnix();
  header.sleepStartSteps = motionController.NbSteps();
  header.cuesFired = 0;
  header.deepMinHr = 0;
  header.maxHr = 0;
  header.hrSpikeCount = 0;
  header.hrDipCount = 0;
  header.hrCount = 0;
  header.hrSum = 0;
  header.pendingOutcome = 0;

  sleepMinutes = 0;
  stillMinutes = 0;
  minutesSinceHrBurst = kEarlyHrIntervalMin - 2U; // first sample ~2 min after sleep start
  remCooldownMin = 0;
  awakeMotionMin = 0;
  prevBurstHr = 0;
  deepTop3[0] = deepTop3[1] = deepTop3[2] = 0;
  lastMotionScore = 0;
  prevMinuteSteps = motionController.NbSteps();
  motionController.TakeSleepMotion();
  lastSleepStepTick = xTaskGetTickCount();
  awakeSnoozeUntilTick = 0;
  sampleCount = 0;
  cueAbortedThisNight = false;
  inRemPhase = false;
  preAlarmLightSent = false;
  pendingPrompt = Prompt::None;
  activeCue = CueKind::None;
  waitingForCueAck = false;
  ReleaseHrBurst();

  motorController.RunForDuration(20);
  ScheduleNextTick(kOneMinuteMs);

  pendingSaveFlags |= kSaveHeader;
  if (canAccessFlash) {
    SaveHeader();
  }
}

void LucidController::RestoreQuietSettings() {
  settingsController.SetNotificationStatus(static_cast<Settings::Notification>(header.savedNotifStatus));
  settingsController.SetChimeOption(static_cast<Settings::ChimesOption>(header.savedChimeOption));
  const bool uiHaptics = (header.savedFlags & kSavedUiHaptics) != 0;
  const bool raiseWrist = (header.savedFlags & kSavedRaiseWrist) != 0;
  settingsController.SetUiHapticsEnabled(uiHaptics);
  settingsController.setWakeUpMode(Settings::WakeUpMode::RaiseWrist, raiseWrist);
  if ((header.savedFlags & kSavedBrightnessValid) != 0) {
    settingsController.SetBrightness(
      DecodeBrightness(static_cast<uint8_t>((header.savedFlags & kSavedBrightnessMask) >> kSavedBrightnessShift)));
  }
  settingsController.SaveSettings();
}

void LucidController::WakeUp(MotorController& motorController, bool canAccessFlash) {
  if (header.isSleeping == 0) {
    return;
  }
  ReleaseHrBurst();
  activeCue = CueKind::None;
  waitingForCueAck = false;
  inRemPhase = false;
  preAlarmLightSent = false;

  const uint16_t sleptMin = GetSleepMinutes();
  header.isSleeping = 0;
  RestoreQuietSettings();
  motorController.SetUiHapticsEnabled((header.savedFlags & 1U) != 0);
  if (haService != nullptr) {
    haService->SendLucidEvent(HomeAssistantService::LucidEvent::AwakeConfirmed);
  }

  const uint32_t nightId = header.nextNightId++;
  const uint16_t slot = static_cast<uint16_t>((nightId - 1U) % kMaxHistoryDays);
  const uint32_t today = CurrentEpochDay();
  const uint8_t avgHr = (header.hrCount > 0) ? static_cast<uint8_t>(header.hrSum / header.hrCount) : 0;

  NightRecord rec {};
  rec.nightId = nightId;
  rec.epochDay = (today != 0) ? today : header.sleepStartEpochDay;
  rec.sleepMinutes = sleptMin;
  rec.month = static_cast<uint8_t>(dateTimeController.Month());
  rec.day = dateTimeController.Day();
  rec.deepMinHr = header.deepMinHr;
  rec.avgHr = avgHr;
  rec.maxHr = header.maxHr;
  rec.cuesFired = header.cuesFired;
  rec.hrSpikeCount = header.hrSpikeCount;
  rec.hrDipCount = header.hrDipCount;
  rec.outcome = static_cast<uint8_t>(Outcome::None);
  rec.pulseMsUsed = header.nightPulseMs;
  rec.flags = cueAbortedThisNight ? kFlagCueAborted : 0;
  rec.sampleCount = sampleCount;

  header.totalNights++;
  header.lastSavedNightId = nightId;
  header.lastSavedSlot = slot;
  header.lastSleepMinutes = sleptMin;
  header.pendingOutcome = 1;

  lastSummary.nightId = nightId;
  lastSummary.sleepMinutes = sleptMin;
  lastSummary.deepMinHr = header.deepMinHr;
  lastSummary.avgHr = avgHr;
  lastSummary.maxHr = header.maxHr;
  lastSummary.cuesFired = header.cuesFired;
  lastSummary.hrSpikeCount = header.hrSpikeCount;
  lastSummary.hrDipCount = header.hrDipCount;
  lastSummary.pulseMsUsed = header.nightPulseMs;
  lastSummary.cueAborted = cueAbortedThisNight;

  pendingNightRecord = rec;
  pendingNightSlot = slot;
  pendingPrompt = Prompt::MorningSummary;
  pendingSaveFlags |= (kSaveHeader | kSaveNight | kSavePrune);

  if (canAccessFlash) {
    FlushPendingSave();
  }
  if (header.dayEnabled != 0) {
    ScheduleNextDayCue();
  } else if (timer != nullptr) {
    xTimerStop(timer, 0);
  }
}

void LucidController::RecordOutcome(Outcome outcome, bool canAccessFlash) {
  if (outcome == Outcome::Woke) {
    header.nightPulseMs = static_cast<uint8_t>(std::max<int>(kMinNightPulseMs, static_cast<int>(header.nightPulseMs) - 2));
  } else if (outcome == Outcome::None) {
    header.nightPulseMs = static_cast<uint8_t>(std::min<int>(kMaxNightPulseMs, static_cast<int>(header.nightPulseMs) + 1));
  } else if (outcome == Outcome::Lucid) {
    header.totalLucid++;
  }
  pendingPrompt = Prompt::Conditions;
  pendingSaveFlags |= kSaveHeader;
  if (canAccessFlash) {
    UpdateOutcomeInHistory(header.lastSavedNightId, header.lastSavedSlot, outcome, -1);
    SaveHeader();
  }
}

void LucidController::RecordConditions(uint8_t conditionsMask, bool canAccessFlash) {
  header.pendingOutcome = 0;
  pendingPrompt = Prompt::None;
  pendingSaveFlags |= kSaveHeader;
  if (canAccessFlash) {
    UpdateOutcomeInHistory(header.lastSavedNightId, header.lastSavedSlot, Outcome::None, conditionsMask);
    SaveHeader();
  }
  if (header.isSleeping == 0 && header.dayEnabled != 0 && nextDayCueTick == 0) {
    ScheduleNextDayCue();
  }
}

void LucidController::ConfirmRealityCheck(bool canAccessFlash) {
  const uint32_t today = CurrentEpochDay();
  if (today != 0) {
    EnsureDayRollover(today);
    if (header.lastCheckDay != today) {
      if (header.lastCheckDay != 0 && today == header.lastCheckDay + 1U) {
        header.checkStreak++;
      } else {
        header.checkStreak = 1;
      }
      if (header.checkStreak > header.bestStreak) {
        header.bestStreak = header.checkStreak;
      }
      header.lastCheckDay = today;
    }
  }
  if (header.dayChecksToday < 255) {
    header.dayChecksToday++;
  }
  pendingPrompt = Prompt::None;
  pendingSaveFlags |= kSaveHeader;
  if (canAccessFlash) {
    SaveHeader();
  }
}

void LucidController::DismissPrompt() {
  pendingPrompt = Prompt::None;
}

void LucidController::SnoozeAwakePrompt() {
  pendingPrompt = Prompt::None;
  awakeMotionMin = 0;
  awakeSnoozeUntilTick = xTaskGetTickCount() + pdMS_TO_TICKS(15U * kOneMinuteMs);
}

void LucidController::PlayTestCue(bool nightMode, MotorController& motorController) {
  if (activeCue != CueKind::None) {
    return;
  }
  StartCue(nightMode ? CueKind::TestNight : CueKind::TestDay, motorController);
}

LucidController::Prompt LucidController::OnTimerDone(MotorController& motorController, bool canAccessFlash) {
  // 1. Continue haptic sequence if active (or fire fallback if BLE 0x09 ACK timed out)
  if (activeCue != CueKind::None) {
    waitingForCueAck = false;
    AdvanceCueStep(motorController);
    return Prompt::None;
  }

  const uint32_t today = CurrentEpochDay();
  if (today != 0) {
    EnsureDayRollover(today);
  }

  // 2. Daytime reality-check cue
  if (header.isSleeping == 0) {
    if (header.dayEnabled == 0) {
      return Prompt::None;
    }
    if (breatheController.IsRunning()) {
      ScheduleNextTick(5U * kOneMinuteMs);
      return Prompt::None;
    }
    pendingPrompt = Prompt::RealityCheck;
    StartCue(CueKind::Day, motorController);
    if (canAccessFlash) {
      FlushPendingSave();
    }
    return Prompt::RealityCheck;
  }

  // 3. Sleeping state machine: finish an in-progress HR burst first
  if (hrBurstActive) {
    FinishHrBurst(sleepMinutes, lastMotionScore, motorController);
    if (activeCue == CueKind::None) {
      ScheduleNextTick(kOneMinuteMs);
    }
    return Prompt::None;
  }

  // 4. Advance sleep clock by 1 minute (using real tick delta for accuracy)
  const TickType_t now = xTaskGetTickCount();
  const uint32_t dtMin = std::max<uint32_t>(1U, static_cast<uint32_t>((now - lastSleepStepTick) / pdMS_TO_TICKS(kOneMinuteMs)));
  lastSleepStepTick = now;
  sleepMinutes = GetSleepMinutes();
  minutesSinceHrBurst = static_cast<uint16_t>(minutesSinceHrBurst + dtMin);
  if (remCooldownMin > 0) {
    remCooldownMin = (remCooldownMin > dtMin) ? static_cast<uint16_t>(remCooldownMin - dtMin) : 0;
  }

  const uint32_t curSteps = motionController.NbSteps();
  const uint32_t stepsDelta = (curSteps >= prevMinuteSteps) ? (curSteps - prevMinuteSteps) : curSteps;
  prevMinuteSteps = curSteps;
  const uint32_t rawMotion = motionController.TakeSleepMotion();
  lastMotionScore = static_cast<uint8_t>(std::min<uint32_t>(rawMotion / 256U, 255U));

  if (lastMotionScore <= kStillMotionScoreMax && stepsDelta == 0) {
    stillMinutes = static_cast<uint16_t>(stillMinutes + dtMin);
  } else {
    if (inRemPhase && (lastMotionScore >= 6U || stepsDelta > 0)) {
      inRemPhase = false;
      NotifyPreAlarmRemDoneIfDue();
    }
    stillMinutes = 0;
  }

  // Auto-wake prompt if user got up and forgot to tap "I'm Awake"
  if (sleepMinutes >= kAwakeMinSleepMinutes && (stepsDelta >= kAwakeStepsPerMin || lastMotionScore >= kAwakeMotionScoreMin)) {
    awakeMotionMin = static_cast<uint8_t>(std::min<int>(awakeMotionMin + 1, 10));
    if (awakeMotionMin >= 2 && static_cast<int32_t>(now - awakeSnoozeUntilTick) >= 0) {
      awakeMotionMin = 0;
      pendingPrompt = Prompt::AwakeCheck;
      ScheduleNextTick(kOneMinuteMs);
      return Prompt::AwakeCheck;
    }
  } else if (awakeMotionMin > 0) {
    awakeMotionMin--;
  }

  // Sample HR: every 20 min early night, every 4 min in 6.0 h+ REM window or final 60 min before watch alarm
  const bool nearAlarm = (sleepMinutes >= kAwakeMinSleepMinutes && MinutesToNextAlarm() <= 60U);
  const uint32_t interval = (sleepMinutes >= kRemWindowStartMin || nearAlarm) ? kRemHrIntervalMin : kEarlyHrIntervalMin;
  if (minutesSinceHrBurst >= interval && !breatheController.IsRunning()) {
    minutesSinceHrBurst = 0;
    BeginHrBurst();
    ScheduleNextTick(kHrBurstMs);
    return Prompt::None;
  }

  ScheduleNextTick(kOneMinuteMs);
  return Prompt::None;
}
