#include "components/breathe/BreatheController.h"
#include "components/datetime/DateTimeController.h"
#include "components/fs/FS.h"
#include "components/heartrate/HeartRateController.h"
#include "components/motor/MotorController.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

using namespace Pinetime::Controllers;

static_assert(sizeof(BreatheController::StorageHeader) == 32, "StorageHeader size must remain stable for LittleFS");
static_assert(sizeof(BreatheController::SessionRecord) == 24, "SessionRecord size must remain stable for LittleFS");

namespace {
  constexpr float kPi = 3.14159265f;
  constexpr float kTwoPi = 6.28318530f;

  constexpr const char* kStoragePath = "/breathe.dat";
  constexpr uint32_t kStorageMagic = 0x42525448U; // "BRTH"
  constexpr uint16_t kStorageVersion = 1U;

  // Gentle meditative haptic vocabulary for eyes-closed operation:
  // Shorter pulses keep PineTime's ERM motor below full RPM for a soft, calm feel.
  // - Inhale:   soft ascending double tap (16ms -> 130ms -> 30ms)
  // - Hold:     delicate micro-tick (14ms)
  // - Exhale:   soft warm release hum (48ms)
  // - Complete: gentle triple pulse (26ms -> 170ms -> 26ms -> 170ms -> 26ms)
  constexpr uint8_t kInhalePulse1Ms = 16;
  constexpr uint8_t kInhalePulse2Ms = 30;
  constexpr uint16_t kInhaleGapMs = 130;

  constexpr uint8_t kHoldPulseMs = 14;
  constexpr uint8_t kExhalePulseMs = 48;

  constexpr uint8_t kCompletePulseMs = 26;
  constexpr uint16_t kCompleteGapMs = 170;

  inline uint32_t TicksToMs(uint32_t ticks) {
    return static_cast<uint32_t>((static_cast<uint64_t>(ticks) * 1000ULL) / configTICK_RATE_HZ);
  }

  inline uint32_t RecordOffset(uint16_t slot) {
    return static_cast<uint32_t>(sizeof(BreatheController::StorageHeader)) +
           static_cast<uint32_t>(slot) * static_cast<uint32_t>(sizeof(BreatheController::SessionRecord));
  }
}

// Howard Hinnant's civil-to-days algorithm (exact Gregorian day count since 1970-01-01)
uint32_t BreatheController::DaysFromCivil(int32_t year, uint32_t month, uint32_t day) {
  year -= (month <= 2U) ? 1 : 0;
  const int32_t era = (year >= 0 ? year : year - 399) / 400;
  const uint32_t yoe = static_cast<uint32_t>(year - era * 400);
  const uint32_t doy = (153U * (month + (month > 2U ? static_cast<uint32_t>(-3) : 9U)) + 2U) / 5U + day - 1U;
  const uint32_t doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
  const int64_t days = static_cast<int64_t>(era) * 146097LL + static_cast<int64_t>(doe) - 719468LL;
  return (days > 0) ? static_cast<uint32_t>(days) : 0U;
}

const char* BreatheController::GetScoreTierName(uint8_t score) {
  if (score >= 80U) {
    return "Deep Calm";
  }
  if (score >= 60U) {
    return "Flow";
  }
  if (score >= 40U) {
    return "Steady";
  }
  return "Warm-up";
}

const char* BreatheController::GetRankName(uint32_t totalMinutes) {
  if (totalMinutes >= 1000U) {
    return "Zen";
  }
  if (totalMinutes >= 300U) {
    return "Monk";
  }
  if (totalMinutes >= 100U) {
    return "Flow";
  }
  if (totalMinutes >= 30U) {
    return "Steady";
  }
  return "Novice";
}

BreatheController::BreatheController(void* const timerData,
                                     TimerCallbackFunction_t timerCallbackFunction,
                                     HeartRateController& heartRateController,
                                     DateTime& dateTimeController,
                                     FS& filesystem)
  : timer(timerData, timerCallbackFunction),
    heartRateController(heartRateController),
    dateTimeController(dateTimeController),
    filesystem(filesystem) {
  stats.magic = kStorageMagic;
  stats.version = kStorageVersion;
  stats.nextSessionId = 1U;
}

void BreatheController::Init() {
  stats = StorageHeader {};
  stats.magic = kStorageMagic;
  stats.version = kStorageVersion;
  stats.nextSessionId = 1U;

  lfs_file_t file;
  if (filesystem.FileOpen(&file, kStoragePath, LFS_O_RDONLY) == LFS_ERR_OK) {
    StorageHeader loaded {};
    const int n = filesystem.FileRead(&file, reinterpret_cast<uint8_t*>(&loaded), sizeof(loaded));
    filesystem.FileClose(&file);
    if (n == static_cast<int>(sizeof(loaded)) && loaded.magic == kStorageMagic && loaded.version == kStorageVersion &&
        loaded.recordCount <= kMaxHistoryRecords && loaded.writeIndex < kMaxHistoryRecords) {
      stats = loaded;
      if (stats.nextSessionId == 0U) {
        stats.nextSessionId = 1U;
      }
    }
  }
  storageInitialized = true;
}

void BreatheController::FlushPendingSave() {
  if (!pendingSave) {
    return;
  }
  if (!storageInitialized) {
    Init();
  }

  lfs_file_t file;
  if (filesystem.FileOpen(&file, kStoragePath, LFS_O_RDWR | LFS_O_CREAT) != LFS_ERR_OK) {
    return;
  }

  const uint32_t recOff = RecordOffset(pendingWriteSlot);
  bool ok = true;
  if (filesystem.FileSeek(&file, 0U) < 0 ||
      filesystem.FileWrite(&file, reinterpret_cast<const uint8_t*>(&stats), sizeof(stats)) != static_cast<int>(sizeof(stats))) {
    ok = false;
  }
  if (ok) {
    if (filesystem.FileSeek(&file, recOff) < 0 ||
        filesystem.FileWrite(&file, reinterpret_cast<const uint8_t*>(&pendingRecord), sizeof(pendingRecord)) !=
          static_cast<int>(sizeof(pendingRecord))) {
      ok = false;
    }
  }
  if (filesystem.FileClose(&file) != LFS_ERR_OK) {
    ok = false;
  }

  if (ok) {
    pendingSave = false;
  }
}

size_t BreatheController::LoadRecentSessions(SessionRecord* outBuffer, size_t maxCount) {
  if (outBuffer == nullptr || maxCount == 0U) {
    return 0U;
  }
  FlushPendingSave();
  if (!storageInitialized) {
    Init();
  }

  const size_t available = std::min<size_t>(stats.recordCount, kMaxHistoryRecords);
  const size_t toRead = std::min(available, maxCount);
  if (toRead == 0U) {
    return 0U;
  }

  lfs_file_t file;
  if (filesystem.FileOpen(&file, kStoragePath, LFS_O_RDONLY) != LFS_ERR_OK) {
    return 0U;
  }

  size_t loaded = 0U;
  for (size_t i = 0; i < toRead; ++i) {
    // Newest entry is at (writeIndex - 1 - i) mod kMaxHistoryRecords
    const uint16_t slot = static_cast<uint16_t>((stats.writeIndex + kMaxHistoryRecords - 1U - (i % kMaxHistoryRecords)) % kMaxHistoryRecords);
    if (filesystem.FileSeek(&file, RecordOffset(slot)) < 0) {
      break;
    }
    SessionRecord rec {};
    if (filesystem.FileRead(&file, reinterpret_cast<uint8_t*>(&rec), sizeof(rec)) != static_cast<int>(sizeof(rec))) {
      break;
    }
    outBuffer[loaded++] = rec;
  }

  filesystem.FileClose(&file);
  return loaded;
}

uint16_t BreatheController::GetEffectiveStreak() const {
  if (stats.totalSessions == 0U || stats.currentStreak == 0U) {
    return 0U;
  }
  const uint16_t year = dateTimeController.Year();
  if (year < 2024U || stats.lastSessionDay == 0U) {
    // Clock not synced over BLE yet: keep persisted streak intact rather than falsely zeroing
    return stats.currentStreak;
  }
  const uint32_t today =
    DaysFromCivil(static_cast<int32_t>(year), static_cast<uint32_t>(dateTimeController.Month()), dateTimeController.Day());
  if (today <= stats.lastSessionDay + 1U) {
    return stats.currentStreak;
  }
  return 0U;
}

uint8_t BreatheController::ComputeCalmScore(bool hasHr,
                                            bool hasSync,
                                            uint8_t syncPct,
                                            uint8_t startHr,
                                            uint8_t minHr,
                                            uint16_t elapsedSec,
                                            uint8_t targetMin) const {
  if (!hasHr) {
    return 0U;
  }

  const float targetSec = std::max(60.0f, static_cast<float>(targetMin) * 60.0f);
  const float completionRatio = std::clamp(static_cast<float>(elapsedSec) / targetSec, 0.0f, 1.0f);
  const float completionPts = 20.0f * completionRatio;

  const float syncPts = hasSync ? (55.0f * std::clamp(static_cast<float>(syncPct) / 100.0f, 0.0f, 1.0f)) : 0.0f;

  const int hrDrop = (startHr > minHr && minHr > 0U) ? (static_cast<int>(startHr) - static_cast<int>(minHr)) : 0;
  const float dropPts = 25.0f * std::clamp(static_cast<float>(hrDrop) / 8.0f, 0.0f, 1.0f);

  return static_cast<uint8_t>(std::clamp<int>(static_cast<int>(completionPts + syncPts + dropPts + 0.5f), 0, 100));
}

void BreatheController::Start(Mode mode, uint8_t durationMinutes, MotorController& motorController, bool canAccessFlash) {
  if (canAccessFlash) {
    FlushPendingSave();
    if (!storageInitialized) {
      Init();
    }
  }
  timer.StopTimer();

  activeMode = mode;
  targetMinutes = durationMinutes;
  sessionDurationMs = static_cast<uint32_t>(durationMinutes) * 60000U;
  completedCycles = 0;
  hasSummary = false;
  summary = Summary {};
  pendingHapticPulses = 0;

  const TickType_t now = xTaskGetTickCount();
  sessionStartTick = now;

  // Reset published biofeedback outputs & bump sequence so HeartRateTask resets its accumulators
  const auto& spec = GetModeSpec(activeMode);
  const uint32_t cycleMs = spec.CycleMs();
  const uint32_t cycleTicks = std::max<uint32_t>(1U, static_cast<uint32_t>(pdMS_TO_TICKS(cycleMs)));
  const uint16_t cycleSec = static_cast<uint16_t>((cycleMs + 500U) / 1000U);

  liveSyncPct.store(-1, std::memory_order_relaxed);
  liveAvgSyncPct.store(0, std::memory_order_relaxed);
  liveStartHr.store(0, std::memory_order_relaxed);
  liveEndHr.store(0, std::memory_order_relaxed);
  liveAvgHr.store(0, std::memory_order_relaxed);
  liveMinHr.store(0, std::memory_order_relaxed);
  liveLastHr.store(0, std::memory_order_relaxed);
  liveHrSamples.store(0, std::memory_order_relaxed);
  liveSyncSamples.store(0, std::memory_order_relaxed);

  cyclePeriodTicks.store(cycleTicks, std::memory_order_relaxed);
  cyclePeriodSec.store(cycleSec, std::memory_order_relaxed);
  cycleStartTick.store(static_cast<uint32_t>(now), std::memory_order_relaxed);
  sessionSeq.fetch_add(1U, std::memory_order_acq_rel);
  bioActive.store(true, std::memory_order_release);

  // Ensure HR sensor runs continuously even when the screen turns off
  if (!hrHoldActive) {
    wasHrRunningBeforeSession = (heartRateController.State() != HeartRateController::States::Stopped);
    hrHoldActive = true;
  }
  heartRateController.SetSampleCallback(&BreatheController::OnHeartRateSampleThunk, this);
  heartRateController.SetKeepRunningWhileSleeping(true);
  if (!wasHrRunningBeforeSession || heartRateController.State() == HeartRateController::States::Stopped) {
    heartRateController.Enable();
  }

  EnterPhase(Phase::Inhale, now, motorController);
}

void BreatheController::Stop(bool canAccessFlash) {
  if (!IsRunning() && phase != Phase::Completed) {
    return;
  }

  const TickType_t now = xTaskGetTickCount();
  const uint32_t elapsedMs = TicksToMs(static_cast<uint32_t>(now - sessionStartTick));
  const bool shouldRecord = IsRunning() && (elapsedMs >= 60000U) && (completedCycles >= 1U);

  timer.StopTimer();
  pendingHapticPulses = 0;
  bioActive.store(false, std::memory_order_release);
  ReleaseHeartRate();

  if (shouldRecord) {
    RecordCompletedSession(now, false);
    hasSummary = true;
    phase = Phase::Completed;
    if (canAccessFlash) {
      FlushPendingSave();
    }
  } else {
    hasSummary = false;
    phase = Phase::Idle;
  }
}

void BreatheController::ClearSummary() {
  hasSummary = false;
  if (phase == Phase::Completed) {
    timer.StopTimer();
    pendingHapticPulses = 0;
    phase = Phase::Idle;
  }
}

void BreatheController::ReleaseHeartRate() {
  if (!hrHoldActive) {
    return;
  }
  hrHoldActive = false;
  heartRateController.SetSampleCallback(nullptr, nullptr);
  heartRateController.SetKeepRunningWhileSleeping(false);
  if (!wasHrRunningBeforeSession) {
    heartRateController.Disable();
  }
}

void BreatheController::RecordCompletedSession(TickType_t nowTick, bool fullCompletion) {
  summary = Summary {};
  summary.mode = activeMode;
  summary.targetMinutes = targetMinutes;
  summary.elapsedSeconds =
    static_cast<uint16_t>(std::min<uint32_t>(TicksToMs(static_cast<uint32_t>(nowTick - sessionStartTick)) / 1000U, 65535U));
  summary.completedCycles = completedCycles;

  const uint16_t hrSamples = liveHrSamples.load(std::memory_order_acquire);
  summary.hasHrData = (hrSamples > 0U);
  if (summary.hasHrData) {
    summary.startHr = liveStartHr.load(std::memory_order_acquire);
    summary.avgHr = liveAvgHr.load(std::memory_order_acquire);
    summary.minHr = liveMinHr.load(std::memory_order_acquire);
    summary.endHr = liveEndHr.load(std::memory_order_acquire);
  }

  const uint16_t syncSamples = liveSyncSamples.load(std::memory_order_acquire);
  summary.hasSyncData = (syncSamples > 0U);
  summary.avgSyncPct = summary.hasSyncData ? liveAvgSyncPct.load(std::memory_order_acquire) : 0U;

  summary.calmScore = ComputeCalmScore(summary.hasHrData,
                                       summary.hasSyncData,
                                       summary.avgSyncPct,
                                       summary.startHr,
                                       summary.minHr,
                                       summary.elapsedSeconds,
                                       summary.targetMinutes);

  // Snapshot prior stats to detect genuine Personal Records
  const bool hadPreviousSessions = (stats.totalSessions > 0U);
  const uint8_t prevBestScore = stats.bestScore;
  const uint8_t prevBestSync = stats.bestSyncPct;
  const uint8_t prevLowestHr = stats.lowestHr;
  const uint16_t prevBestStreak = stats.bestStreak;

  summary.isFirstSession = !hadPreviousSessions;

  // Update strict daily streak using local calendar day
  const uint16_t year = dateTimeController.Year();
  const uint8_t month = static_cast<uint8_t>(dateTimeController.Month());
  const uint8_t day = dateTimeController.Day();
  if (year >= 2024U) {
    const uint32_t today = DaysFromCivil(static_cast<int32_t>(year), month, day);
    if (stats.lastSessionDay == 0U) {
      stats.currentStreak = 1U;
      stats.lastSessionDay = today;
    } else if (today == stats.lastSessionDay) {
      if (stats.currentStreak == 0U) {
        stats.currentStreak = 1U;
      }
    } else if (today == stats.lastSessionDay + 1U) {
      ++stats.currentStreak;
      stats.lastSessionDay = today;
    } else if (today > stats.lastSessionDay + 1U) {
      stats.currentStreak = 1U;
      stats.lastSessionDay = today;
    }
  } else if (stats.currentStreak == 0U) {
    stats.currentStreak = 1U;
  }

  if (stats.currentStreak > stats.bestStreak) {
    stats.bestStreak = stats.currentStreak;
  }
  summary.streakDays = stats.currentStreak;

  // Lifetime counters
  ++stats.totalSessions;
  const uint32_t sessionMinutes = std::max<uint32_t>(1U, (static_cast<uint32_t>(summary.elapsedSeconds) + 30U) / 60U);
  stats.totalMinutes += sessionMinutes;

  // Personal Records
  if (summary.hasHrData && summary.calmScore > prevBestScore) {
    stats.bestScore = summary.calmScore;
    summary.newBestScore = hadPreviousSessions;
  }
  if (summary.hasSyncData && summary.avgSyncPct > prevBestSync) {
    stats.bestSyncPct = summary.avgSyncPct;
    summary.newBestSync = hadPreviousSessions;
  }
  if (summary.hasHrData && summary.minHr > 0U && (prevLowestHr == 0U || summary.minHr < prevLowestHr)) {
    stats.lowestHr = summary.minHr;
    summary.newLowestHr = hadPreviousSessions && (prevLowestHr > 0U);
  }
  if (stats.bestStreak > prevBestStreak && stats.bestStreak >= 2U) {
    summary.newBestStreak = hadPreviousSessions;
  }

  // Stage compact 24-byte SessionRecord for ring buffer write (flushed only when SPI flash is awake!)
  const uint16_t slot = static_cast<uint16_t>(stats.writeIndex % kMaxHistoryRecords);
  pendingWriteSlot = slot;
  stats.writeIndex = static_cast<uint16_t>((slot + 1U) % kMaxHistoryRecords);
  if (stats.recordCount < kMaxHistoryRecords) {
    ++stats.recordCount;
  }

  const auto utcSec = std::chrono::duration_cast<std::chrono::seconds>(dateTimeController.UTCDateTime().time_since_epoch()).count();

  pendingRecord = SessionRecord {};
  pendingRecord.sessionId = stats.nextSessionId++;
  pendingRecord.unixTime = (utcSec > 0) ? static_cast<uint32_t>(utcSec) : 0U;
  pendingRecord.elapsedSeconds = summary.elapsedSeconds;
  pendingRecord.completedCycles = summary.completedCycles;
  pendingRecord.mode = static_cast<uint8_t>(summary.mode);
  pendingRecord.targetMinutes = summary.targetMinutes;
  pendingRecord.startHr = summary.startHr;
  pendingRecord.endHr = summary.endHr;
  pendingRecord.minHr = summary.minHr;
  pendingRecord.avgHr = summary.avgHr;
  pendingRecord.avgSyncPct = summary.avgSyncPct;
  pendingRecord.calmScore = summary.calmScore;
  pendingRecord.flags = (summary.hasHrData ? kFlagHasHrData : 0U) | (summary.hasSyncData ? kFlagHasSyncData : 0U) |
                        (fullCompletion ? kFlagFullCompletion : 0U);
  pendingRecord.month = month;
  pendingRecord.day = day;
  pendingRecord.reserved = 0U;

  pendingSave = true;
}

void BreatheController::CompleteSession(TickType_t nowTick,
                                        MotorController& motorController,
                                        bool playCompletionHaptic,
                                        bool fullCompletion,
                                        bool canAccessFlash) {
  timer.StopTimer();
  bioActive.store(false, std::memory_order_release);
  ReleaseHeartRate();
  RecordCompletedSession(nowTick, fullCompletion);
  hasSummary = true;
  phase = Phase::Completed;

  if (canAccessFlash) {
    FlushPendingSave();
  }

  if (playCompletionHaptic) {
    motorController.RunForDuration(kCompletePulseMs);
    pendingHapticPulses = 2;
    nextPulseDurationMs = kCompletePulseMs;
    nextPulseGapMs = kCompleteGapMs;
    timer.StartTimer(std::chrono::milliseconds(nextPulseGapMs));
  } else {
    pendingHapticPulses = 0;
  }
}

void BreatheController::EnterPhase(Phase nextPhase, TickType_t nowTick, MotorController& motorController) {
  const auto& spec = GetModeSpec(activeMode);
  phase = nextPhase;
  phaseStartTick = nowTick;

  uint32_t durMs = 0;
  pendingHapticPulses = 0;

  switch (nextPhase) {
    case Phase::Inhale:
      durMs = spec.inhaleMs;
      cycleStartTick.store(static_cast<uint32_t>(nowTick), std::memory_order_release);
      motorController.RunForDuration(kInhalePulse1Ms);
      pendingHapticPulses = 1;
      nextPulseDurationMs = kInhalePulse2Ms;
      nextPulseGapMs = kInhaleGapMs;
      break;
    case Phase::HoldIn:
      durMs = spec.holdInMs;
      motorController.RunForDuration(kHoldPulseMs);
      break;
    case Phase::Exhale:
      durMs = spec.exhaleMs;
      motorController.RunForDuration(kExhalePulseMs);
      break;
    case Phase::HoldOut:
      durMs = spec.holdOutMs;
      motorController.RunForDuration(kHoldPulseMs);
      break;
    case Phase::Idle:
    case Phase::Completed:
      return;
  }

  phaseDurationMs = durMs;
  phaseEndTick = nowTick + pdMS_TO_TICKS(durMs);
  ScheduleNextTimer(nowTick);
}

void BreatheController::ScheduleNextTimer(TickType_t nowTick) {
  const int32_t remTicks = static_cast<int32_t>(phaseEndTick - nowTick);
  const uint32_t remMs = (remTicks > 0) ? TicksToMs(static_cast<uint32_t>(remTicks)) : 0U;

  if (pendingHapticPulses > 0U && remMs > static_cast<uint32_t>(nextPulseGapMs) + 20U) {
    timer.StartTimer(std::chrono::milliseconds(nextPulseGapMs));
  } else {
    pendingHapticPulses = 0;
    timer.StartTimer(std::chrono::milliseconds(std::max<uint32_t>(remMs, 20U)));
  }
}

void BreatheController::OnTimerDone(MotorController& motorController, bool canAccessFlash) {
  const TickType_t now = xTaskGetTickCount();

  if (phase == Phase::Completed) {
    if (pendingHapticPulses > 0U) {
      motorController.RunForDuration(nextPulseDurationMs);
      --pendingHapticPulses;
      if (pendingHapticPulses > 0U) {
        timer.StartTimer(std::chrono::milliseconds(nextPulseGapMs));
      }
    }
    return;
  }

  if (!IsRunning()) {
    return;
  }

  // Handle mid-phase haptic sub-pulses without disturbing phase wall-clock alignment
  if (pendingHapticPulses > 0U) {
    motorController.RunForDuration(nextPulseDurationMs);
    --pendingHapticPulses;
    const int32_t remTicks = static_cast<int32_t>(phaseEndTick - now);
    if (remTicks > static_cast<int32_t>(pdMS_TO_TICKS(30))) {
      ScheduleNextTimer(now);
      return;
    }
    pendingHapticPulses = 0;
  }

  const auto& spec = GetModeSpec(activeMode);
  const uint32_t elapsedMs = TicksToMs(static_cast<uint32_t>(now - sessionStartTick));

  switch (phase) {
    case Phase::Inhale:
      if (spec.holdInMs > 0U) {
        EnterPhase(Phase::HoldIn, now, motorController);
      } else {
        EnterPhase(Phase::Exhale, now, motorController);
      }
      break;

    case Phase::HoldIn:
      EnterPhase(Phase::Exhale, now, motorController);
      break;

    case Phase::Exhale:
      if (spec.holdOutMs > 0U) {
        EnterPhase(Phase::HoldOut, now, motorController);
      } else {
        ++completedCycles;
        // Always complete the full breath cycle (never interrupt mid-inhale or mid-exhale)
        if (elapsedMs + 250U >= sessionDurationMs) {
          CompleteSession(now, motorController, true, true, canAccessFlash);
        } else {
          EnterPhase(Phase::Inhale, now, motorController);
        }
      }
      break;

    case Phase::HoldOut:
      ++completedCycles;
      if (elapsedMs + 250U >= sessionDurationMs) {
        CompleteSession(now, motorController, true, true, canAccessFlash);
      } else {
        EnterPhase(Phase::Inhale, now, motorController);
      }
      break;

    case Phase::Idle:
    case Phase::Completed:
      break;
  }
}

float BreatheController::GetCircleFraction(TickType_t nowTick) const {
  if (phase == Phase::HoldIn) {
    return 1.0f;
  }
  if (phase == Phase::HoldOut || phase == Phase::Idle || phase == Phase::Completed) {
    return 0.0f;
  }
  if (phaseDurationMs == 0U) {
    return 0.0f;
  }

  const uint32_t elapsedMs = TicksToMs(static_cast<uint32_t>(nowTick - phaseStartTick));
  float t = static_cast<float>(elapsedMs) / static_cast<float>(phaseDurationMs);
  t = std::clamp(t, 0.0f, 1.0f);

  // Smooth half-cosine ease-in-out for organic lung expansion/contraction
  const float eased = 0.5f * (1.0f - std::cos(kPi * t));
  return (phase == Phase::Inhale) ? eased : (1.0f - eased);
}

uint32_t BreatheController::GetRemainingSeconds(TickType_t nowTick) const {
  if (!IsRunning()) {
    return 0U;
  }
  const uint32_t elapsedMs = TicksToMs(static_cast<uint32_t>(nowTick - sessionStartTick));
  if (elapsedMs >= sessionDurationMs) {
    return 0U;
  }
  return (sessionDurationMs - elapsedMs + 999U) / 1000U;
}

void BreatheController::OnHeartRateSampleThunk(void* ctx, uint16_t bpmTenth) {
  if (ctx != nullptr) {
    static_cast<BreatheController*>(ctx)->OnHeartRateSample(bpmTenth);
  }
}

void BreatheController::OnHeartRateSample(uint16_t bpmTenth) {
  if (!bioActive.load(std::memory_order_acquire) || bpmTenth == 0U) {
    return;
  }

  const uint32_t seq = sessionSeq.load(std::memory_order_acquire);
  if (seq != seenSessionSeq) {
    seenSessionSeq = seq;
    baselineBpm = 0.0f;
    endHrEma = 0.0f;
    iAcc = 0.0f;
    qAcc = 0.0f;
    pAcc = 0.0f;
    startHrSum = 0.0f;
    hrSum = 0.0f;
    syncSum = 0U;
    hrCount = 0U;
    syncCount = 0U;
    minHrTenth = 0xFFFFU;
    startHrCount = 0U;
  }

  const float bpm = static_cast<float>(bpmTenth) * 0.1f;
  ++hrCount;
  hrSum += bpm;
  if (bpmTenth < minHrTenth) {
    minHrTenth = bpmTenth;
  }
  if (startHrCount < 10U) {
    startHrSum += bpm;
    ++startHrCount;
  }

  const uint16_t cycleSec = std::max<uint16_t>(4U, cyclePeriodSec.load(std::memory_order_relaxed));
  const float cycleSecF = static_cast<float>(cycleSec);

  if (hrCount == 1U) {
    baselineBpm = bpm;
    endHrEma = bpm;
  } else {
    const float alphaBase = 1.0f / (1.5f * cycleSecF);
    baselineBpm += alphaBase * (bpm - baselineBpm);
    // ~20s EMA for endHr so a single last-second anticipation/movement spike doesn't skew summary
    endHrEma += 0.05f * (bpm - endHrEma);
  }

  // Soft-clamp detrended HR deviation so isolated motion artifacts don't dominate variance
  const float d = std::clamp(bpm - baselineBpm, -12.0f, 12.0f);

  const uint32_t periodTicks = std::max<uint32_t>(1U, cyclePeriodTicks.load(std::memory_order_relaxed));
  const uint32_t cycStart = cycleStartTick.load(std::memory_order_acquire);
  const uint32_t elapsedTicks = static_cast<uint32_t>(xTaskGetTickCount()) - cycStart;
  const uint32_t modTicks = elapsedTicks % periodTicks;
  const float theta = kTwoPi * (static_cast<float>(modTicks) / static_cast<float>(periodTicks));

  // Quadrature lock-in demodulator at the exact guided breath frequency (phase-lag invariant)
  const float steadyAlpha = 1.0f / (2.5f * cycleSecF);
  const float alpha = (hrCount <= cycleSec) ? (1.0f / static_cast<float>(hrCount)) : steadyAlpha;

  iAcc = (1.0f - alpha) * iAcc + alpha * (d * std::cos(theta));
  qAcc = (1.0f - alpha) * qAcc + alpha * (d * std::sin(theta));
  pAcc = (1.0f - alpha) * pAcc + alpha * (d * d);

  // Publish HR snapshots
  const uint8_t roundedLast = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(bpm + 0.5f), 0, 255));
  const uint8_t roundedStart =
    static_cast<uint8_t>(std::clamp<int>(static_cast<int>((startHrSum / static_cast<float>(startHrCount)) + 0.5f), 0, 255));
  const uint8_t roundedEnd = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(endHrEma + 0.5f), 0, 255));
  const uint8_t roundedAvg =
    static_cast<uint8_t>(std::clamp<int>(static_cast<int>((hrSum / static_cast<float>(hrCount)) + 0.5f), 0, 255));
  const uint8_t roundedMin = static_cast<uint8_t>(std::clamp<int>(static_cast<int>((minHrTenth + 5U) / 10U), 0, 255));

  liveLastHr.store(roundedLast, std::memory_order_relaxed);
  liveStartHr.store(roundedStart, std::memory_order_relaxed);
  liveEndHr.store(roundedEnd, std::memory_order_relaxed);
  liveAvgHr.store(roundedAvg, std::memory_order_relaxed);
  liveMinHr.store(roundedMin, std::memory_order_relaxed);
  liveHrSamples.store(hrCount, std::memory_order_release);

  // Start publishing Breath-Heart Sync % once at least 1 full breath cycle has been observed
  if (hrCount >= cycleSec) {
    // Pure sinusoid at breath freq has 2*(I^2 + Q^2) / P == 1.0; floor 0.25 BPM^2 rejects flatline noise
    const float coh = std::clamp((2.0f * (iAcc * iAcc + qAcc * qAcc)) / (pAcc + 0.25f), 0.0f, 1.0f);
    const int pct = std::clamp(static_cast<int>(std::sqrt(coh) * 100.0f + 0.5f), 0, 100);
    syncSum += static_cast<uint32_t>(pct);
    ++syncCount;

    liveSyncPct.store(static_cast<int8_t>(pct), std::memory_order_relaxed);
    liveAvgSyncPct.store(static_cast<uint8_t>((syncSum + syncCount / 2U) / syncCount), std::memory_order_relaxed);
    liveSyncSamples.store(syncCount, std::memory_order_release);
  }
}
