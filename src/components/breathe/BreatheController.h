#pragma once

#include "components/timer/Timer.h"
#include <FreeRTOS.h>
#include <timers.h>
#include <array>
#include <atomic>
#include <cstdint>

namespace Pinetime {
  namespace Controllers {
    class DateTime;
    class FS;
    class HeartRateController;
    class MotorController;

    class BreatheController {
    public:
      enum class Mode : uint8_t {
        Resonance = 0,
        Box = 1,
        Relax478 = 2,
        Extended = 3,
      };

      enum class Phase : uint8_t {
        Idle = 0,
        Inhale,
        HoldIn,
        Exhale,
        HoldOut,
        Completed,
      };

      struct ModeSpec {
        const char* name;
        const char* shortName;
        const char* pattern;
        uint16_t inhaleMs;
        uint16_t holdInMs;
        uint16_t exhaleMs;
        uint16_t holdOutMs;

        constexpr uint32_t CycleMs() const {
          return static_cast<uint32_t>(inhaleMs) + holdInMs + exhaleMs + holdOutMs;
        }
      };

      static constexpr uint8_t kFlagHasHrData = 1U << 0;
      static constexpr uint8_t kFlagHasSyncData = 1U << 1;
      static constexpr uint8_t kFlagSyncedToHa = 1U << 2;
      static constexpr uint8_t kFlagFullCompletion = 1U << 3;
      static constexpr uint8_t kMaxHistoryRecords = 50U;

      // Persisted LittleFS header (32 bytes)
      struct StorageHeader {
        uint32_t magic = 0;
        uint16_t version = 0;
        uint16_t recordCount = 0;    // 0..kMaxHistoryRecords
        uint16_t writeIndex = 0;     // Next ring slot (0..kMaxHistoryRecords-1)
        uint16_t currentStreak = 0;  // Consecutive active calendar days
        uint16_t bestStreak = 0;     // All-time longest daily streak
        uint16_t totalSessions = 0;  // Lifetime recorded sessions
        uint32_t totalMinutes = 0;   // Lifetime mindful minutes
        uint32_t lastSessionDay = 0; // Civil day number (days since 1970-01-01)
        uint32_t nextSessionId = 1;  // Monotonic session ID (for future HA BLE sync)
        uint8_t bestScore = 0;       // All-time highest Calm Score (0..100)
        uint8_t bestSyncPct = 0;     // All-time highest Breath-Heart Sync %
        uint8_t lowestHr = 0;        // All-time lowest meditation Min HR (0 = none)
        uint8_t reserved = 0;
      };

      // Persisted per-session record (24 bytes, HA-sync ready)
      struct SessionRecord {
        uint32_t sessionId = 0;
        uint32_t unixTime = 0;
        uint16_t elapsedSeconds = 0;
        uint16_t completedCycles = 0;
        uint8_t mode = 0;
        uint8_t targetMinutes = 4;
        uint8_t startHr = 0;
        uint8_t endHr = 0;
        uint8_t minHr = 0;
        uint8_t avgHr = 0;
        uint8_t avgSyncPct = 0;
        uint8_t calmScore = 0;
        uint8_t flags = 0;
        uint8_t month = 0;
        uint8_t day = 0;
        uint8_t reserved = 0;
      };

      struct Summary {
        Mode mode = Mode::Resonance;
        uint8_t targetMinutes = 4;
        uint16_t elapsedSeconds = 0;
        uint16_t completedCycles = 0;
        uint8_t startHr = 0;
        uint8_t avgHr = 0;
        uint8_t minHr = 0;
        uint8_t endHr = 0;
        uint8_t avgSyncPct = 0;
        uint8_t calmScore = 0;
        uint16_t streakDays = 0;
        bool hasHrData = false;
        bool hasSyncData = false;
        bool isFirstSession = false;
        bool newBestScore = false;
        bool newBestSync = false;
        bool newLowestHr = false;
        bool newBestStreak = false;

        bool AnyNewBest() const {
          return newBestScore || newBestSync || newLowestHr || newBestStreak;
        }
      };

      static constexpr size_t ModeCount = 4;
      static constexpr std::array<ModeSpec, ModeCount> Modes {{
        {"Resonance", "Res", "5.5 - 5.5", 5500, 0, 5500, 0},
        {"Box", "Box", "4-4-4-4", 4000, 4000, 4000, 4000},
        {"Relax", "Rlx", "4 - 7 - 8", 4000, 7000, 8000, 0},
        {"Extended", "Ext", "4 - 6", 4000, 0, 6000, 0},
      }};

      static constexpr std::array<uint8_t, 4> DurationMinutes {{4, 8, 12, 16}};

      static const ModeSpec& GetModeSpec(Mode m) {
        const auto idx = static_cast<size_t>(m);
        return Modes[(idx < ModeCount) ? idx : 0];
      }

      static const char* GetScoreTierName(uint8_t score);
      static const char* GetRankName(uint32_t totalMinutes);
      static uint32_t DaysFromCivil(int32_t year, uint32_t month, uint32_t day);

      BreatheController(void* timerData,
                        TimerCallbackFunction_t timerCallbackFunction,
                        HeartRateController& heartRateController,
                        DateTime& dateTimeController,
                        FS& filesystem);

      // Must be called once when SPI flash & LittleFS are awake (e.g. DisplayApp::Init)
      void Init();

      // Must ONLY be called when SPI flash is awake (DisplayApp::States::Running / GoToRunning)
      void FlushPendingSave();

      // Load up to maxCount newest session records (newest first) into outBuffer.
      // Must ONLY be called when SPI flash is awake.
      size_t LoadRecentSessions(SessionRecord* outBuffer, size_t maxCount);

      void Start(Mode mode, uint8_t durationMinutes, MotorController& motorController, bool canAccessFlash = true);
      void Stop(bool canAccessFlash);
      void OnTimerDone(MotorController& motorController, bool canAccessFlash);

      // Called from HeartRateTask context (1 Hz) whenever a valid HR estimate arrives
      static void OnHeartRateSampleThunk(void* ctx, uint16_t bpmTenth);
      void OnHeartRateSample(uint16_t bpmTenth);

      Phase GetPhase() const {
        return phase;
      }

      Mode GetMode() const {
        return activeMode;
      }

      bool IsRunning() const {
        return phase == Phase::Inhale || phase == Phase::HoldIn || phase == Phase::Exhale || phase == Phase::HoldOut;
      }

      bool HasSummary() const {
        return hasSummary;
      }

      const Summary& GetSummary() const {
        return summary;
      }

      void ClearSummary();

      // Stats & gamification accessors
      const StorageHeader& GetStats() const {
        return stats;
      }

      uint16_t GetEffectiveStreak() const;

      // Smooth [0.0f .. 1.0f] circle expansion factor for the current tick
      float GetCircleFraction(TickType_t nowTick) const;

      // Remaining session time in whole seconds (0 once finishing final breath)
      uint32_t GetRemainingSeconds(TickType_t nowTick) const;

      // Live biofeedback readings (safe to read from DisplayApp)
      uint8_t GetLiveHr() const {
        return liveLastHr.load(std::memory_order_acquire);
      }

      // Returns 0..100 when locked in, or -1 while warming up
      int8_t GetLiveSyncPct() const {
        return liveSyncPct.load(std::memory_order_acquire);
      }

      uint16_t GetCompletedCycles() const {
        return completedCycles;
      }

    private:
      void EnterPhase(Phase nextPhase, TickType_t nowTick, MotorController& motorController);
      void CompleteSession(TickType_t nowTick,
                           MotorController& motorController,
                           bool playCompletionHaptic,
                           bool fullCompletion,
                           bool canAccessFlash);
      void ReleaseHeartRate();
      void RecordCompletedSession(TickType_t nowTick, bool fullCompletion);
      void ScheduleNextTimer(TickType_t nowTick);
      uint8_t ComputeCalmScore(bool hasHr, bool hasSync, uint8_t syncPct, uint8_t startHr, uint8_t minHr, uint16_t elapsedSec, uint8_t targetMin) const;

      Timer timer;
      HeartRateController& heartRateController;
      DateTime& dateTimeController;
      FS& filesystem;

      Mode activeMode = Mode::Resonance;
      Phase phase = Phase::Idle;
      uint8_t targetMinutes = 4;
      uint32_t sessionDurationMs = 0;
      TickType_t sessionStartTick = 0;
      TickType_t phaseStartTick = 0;
      TickType_t phaseEndTick = 0;
      uint32_t phaseDurationMs = 0;
      uint16_t completedCycles = 0;

      // Multi-pulse non-blocking haptic sub-step state (DisplayApp context only)
      uint8_t pendingHapticPulses = 0;
      uint8_t nextPulseDurationMs = 0;
      uint16_t nextPulseGapMs = 0;

      // HR restore state
      bool hrHoldActive = false;
      bool wasHrRunningBeforeSession = false;

      // Persistent LittleFS stats + deferred flash write (never touches SPI while asleep)
      bool storageInitialized = false;
      bool pendingSave = false;
      StorageHeader stats {};
      SessionRecord pendingRecord {};
      uint16_t pendingWriteSlot = 0;

      // Cross-task lock-free biofeedback synchronization (DisplayApp -> HeartRateTask)
      std::atomic<bool> bioActive {false};
      std::atomic<uint32_t> sessionSeq {0};
      std::atomic<uint32_t> cycleStartTick {0};
      std::atomic<uint32_t> cyclePeriodTicks {11000};
      std::atomic<uint16_t> cyclePeriodSec {11};

      // HeartRateTask-owned RSA demodulator & HR stats (single writer: HeartRateTask)
      uint32_t seenSessionSeq = 0;
      float baselineBpm = 0.0f;
      float endHrEma = 0.0f;
      float iAcc = 0.0f;
      float qAcc = 0.0f;
      float pAcc = 0.0f;
      float startHrSum = 0.0f;
      float hrSum = 0.0f;
      uint32_t syncSum = 0;
      uint16_t hrCount = 0;
      uint16_t syncCount = 0;
      uint16_t minHrTenth = 0xFFFFu;
      uint8_t startHrCount = 0;

      // Cross-task published biofeedback snapshots (HeartRateTask -> DisplayApp)
      std::atomic<int8_t> liveSyncPct {-1};
      std::atomic<uint8_t> liveAvgSyncPct {0};
      std::atomic<uint8_t> liveStartHr {0};
      std::atomic<uint8_t> liveEndHr {0};
      std::atomic<uint8_t> liveAvgHr {0};
      std::atomic<uint8_t> liveMinHr {0};
      std::atomic<uint8_t> liveLastHr {0};
      std::atomic<uint16_t> liveHrSamples {0};
      std::atomic<uint16_t> liveSyncSamples {0};

      bool hasSummary = false;
      Summary summary {};
    };
  }
}
