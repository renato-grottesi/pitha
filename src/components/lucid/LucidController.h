#pragma once

#include <FreeRTOS.h>
#include <timers.h>
#include <array>
#include <atomic>
#include <cstdint>

namespace Pinetime::Controllers {
  class AlarmController;
  class BreatheController;
  class DateTime;
  class FS;
  class HeartRateController;
  class HomeAssistantService;
  class MotionController;
  class MotorController;
  class Settings;

  class LucidController {
  public:
    enum class Outcome : uint8_t {
      None = 0,
      Woke = 1,
      Dreamt = 2,
      Lucid = 3,
    };

    enum class Prompt : uint8_t {
      None = 0,
      RealityCheck,
      AwakeCheck,
      MorningSummary,
      Conditions,
    };

    static constexpr uint8_t kMaxHistoryDays = 96;
    static constexpr uint8_t kMaxSamples = 64;
    static constexpr uint8_t kMaxRemCuesPerNight = 3;
    static constexpr uint16_t kRemWindowStartMin = 360; // 6.0 h after Sleep Now
    static constexpr uint8_t kDefaultDayStartHour = 9;
    static constexpr uint8_t kDefaultDayEndHour = 21;
    static constexpr uint8_t kDefaultNightPulseMs = 36;
    static constexpr uint8_t kMinNightPulseMs = 28;
    static constexpr uint8_t kMaxNightPulseMs = 52;

    static constexpr uint8_t kSampleRemCue = 1U << 0;
    static constexpr uint8_t kSampleHrSpike = 1U << 1;
    static constexpr uint8_t kSampleHrDip = 1U << 2;
    static constexpr uint8_t kSampleAwake = 1U << 3;

    static constexpr uint8_t kFlagCueAborted = 1U << 0;
    static constexpr uint8_t kFlagSyncedToHa = 1U << 1;

    struct StorageHeader {
      uint32_t magic = 0;
      uint16_t version = 0;
      uint8_t dayEnabled = 1;
      uint8_t remEnabled = 1;
      uint8_t dayStartHour = kDefaultDayStartHour;
      uint8_t dayEndHour = kDefaultDayEndHour;
      uint8_t nightPulseMs = kDefaultNightPulseMs;
      uint8_t isSleeping = 0;
      uint16_t totalLucid = 0;
      uint16_t totalNights = 0;
      uint16_t checkStreak = 0;
      uint16_t bestStreak = 0;
      uint8_t dayChecksToday = 0;
      uint8_t savedNotifStatus = 0;
      uint8_t savedChimeOption = 0;
      uint8_t savedFlags = 0; // bit0=uiHaptics, bit1=raiseWrist
      uint32_t lastCheckDay = 0;
      uint32_t lastDayResetDay = 0;
      uint32_t nextNightId = 1;
      uint32_t sleepStartEpochDay = 0;
      uint32_t sleepStartUnix = 0;
      uint32_t sleepStartSteps = 0;
      uint8_t cuesFired = 0;
      uint8_t deepMinHr = 0;
      uint8_t maxHr = 0;
      uint8_t hrSpikeCount = 0;
      uint8_t hrDipCount = 0;
      uint8_t pendingOutcome = 0;
      uint16_t hrCount = 0;
      uint32_t hrSum = 0;
      uint32_t lastSavedNightId = 0;
      uint16_t lastSavedSlot = 0;
      uint16_t lastSleepMinutes = 0;
      uint32_t checksum = 0;
    };

    struct NightRecord {
      uint32_t nightId = 0;
      uint32_t epochDay = 0;
      uint16_t sleepMinutes = 0;
      uint8_t month = 0;
      uint8_t day = 0;
      uint8_t deepMinHr = 0;
      uint8_t avgHr = 0;
      uint8_t maxHr = 0;
      uint8_t cuesFired = 0;
      uint8_t hrSpikeCount = 0;
      uint8_t hrDipCount = 0;
      uint8_t outcome = 0;
      uint8_t pulseMsUsed = kDefaultNightPulseMs;
      uint8_t flags = 0;
      uint8_t sampleCount = 0;
      uint8_t conditions = 0; // bit0=Refreshed,1=Sleepy,2=Tired,3=Sick,4=Drunk,5=HeavyEx,6=LateWork,7=Stressed
      uint8_t reserved = 0;
    };

    struct TimelineSample {
      uint8_t minDiv5 = 0; // 0..255 => 0..1275 min
      uint8_t hrBpm = 0;
      uint8_t motion = 0;
      uint8_t flags = 0;
    };

    struct Summary {
      uint32_t nightId = 0;
      uint16_t sleepMinutes = 0;
      uint8_t deepMinHr = 0;
      uint8_t avgHr = 0;
      uint8_t maxHr = 0;
      uint8_t cuesFired = 0;
      uint8_t hrSpikeCount = 0;
      uint8_t hrDipCount = 0;
      uint8_t pulseMsUsed = kDefaultNightPulseMs;
      bool cueAborted = false;
    };

    LucidController(void* timerData,
                    TimerCallbackFunction_t timerCb,
                    HeartRateController& heartRateController,
                    BreatheController& breatheController,
                    MotionController& motionController,
                    DateTime& dateTimeController,
                    Settings& settingsController,
                    FS& filesystem);

    void Init();
    void SetServices(const AlarmController* alarm, HomeAssistantService* ha);
    void FlushPendingSave();

    // User actions
    void ToggleDayChecks(bool canAccessFlash);
    void ToggleRemCue(bool canAccessFlash);
    void StartSleep(MotorController& motorController, bool canAccessFlash);
    void WakeUp(MotorController& motorController, bool canAccessFlash);
    void RecordOutcome(Outcome outcome, bool canAccessFlash);
    void RecordConditions(uint8_t conditionsMask, bool canAccessFlash);
    void ConfirmRealityCheck(bool canAccessFlash);
    void DismissPrompt();
    void SnoozeAwakePrompt();
    void PlayTestCue(bool nightMode, MotorController& motorController);
    void CancelActiveHrBurst();

    // Called from DisplayApp task on Messages::LucidTimerDone / Messages::LucidCueAck
    Prompt OnTimerDone(MotorController& motorController, bool canAccessFlash);
    void OnCueAck(MotorController& motorController);

    // Called from HeartRateTask context during an active 30 s overnight HR burst
    static void OnHeartRateSampleThunk(void* ctx, uint16_t bpmTenth);
    void OnHeartRateSample(uint16_t bpmTenth);

    // Loads up to maxCount newest valid night records (within 96 days). Call only when SPI awake.
    // If outDvPct is non-null, fills each slot with rounded % deviation of avgHr vs all earlier valid nights (-128 = unavailable).
    size_t LoadRecentNights(NightRecord* outBuf, size_t maxCount, int8_t* outDvPct = nullptr);

    // State getters
    bool IsSleeping() const {
      return header.isSleeping != 0;
    }
    bool IsDayEnabled() const {
      return header.dayEnabled != 0;
    }
    bool IsRemEnabled() const {
      return header.remEnabled != 0;
    }
    bool HasActivePrompt() const {
      return pendingPrompt != Prompt::None;
    }
    Prompt GetPendingPrompt() const {
      return pendingPrompt;
    }
    const StorageHeader& GetStats() const {
      return header;
    }
    const Summary& GetSummary() const {
      return lastSummary;
    }
    uint16_t GetEffectiveStreak() const;
    uint16_t GetSleepMinutes() const;

  private:
    static constexpr uint8_t kSaveHeader = 1U << 0;
    static constexpr uint8_t kSaveNight = 1U << 1;
    static constexpr uint8_t kSavePrune = 1U << 2;

    enum class CueKind : uint8_t {
      None = 0,
      Day,
      NightRem,
      TestDay,
      TestNight,
    };

    void LoadHeader();
    void SaveHeader();
    void WriteNightAndTimeline(const NightRecord& rec, uint16_t slot);
    void PruneOldNights(uint32_t todayDay);
    void UpdateOutcomeInHistory(uint32_t nightId, uint16_t slot, Outcome outcome, int16_t conditions = -1);

    void EnsureDayRollover(uint32_t todayDay);
    void ScheduleNextTick(uint32_t delayMs);
    void ScheduleNextTickTicks(TickType_t ticks);
    void ScheduleNextDayCue();
    void StartCue(CueKind kind, MotorController& motorController);
    void AdvanceCueStep(MotorController& motorController);
    void BeginHrBurst();
    void FinishHrBurst(uint16_t elapsedMin, uint8_t motionScore, MotorController& motorController);
    void ReleaseHrBurst();
    void RestoreQuietSettings();
    void AppendSample(uint16_t elapsedMin, uint8_t hrBpm, uint8_t motionScore, uint8_t flags);
    uint32_t CurrentUnix() const;
    uint32_t CurrentEpochDay() const;
    uint16_t MinutesToNextAlarm() const;
    void NotifyPreAlarmRemDoneIfDue();
    uint32_t NextRand();

    TimerHandle_t timer = nullptr;
    HeartRateController& heartRateController;
    BreatheController& breatheController;
    MotionController& motionController;
    DateTime& dateTimeController;
    Settings& settingsController;
    FS& filesystem;
    const AlarmController* alarmController = nullptr;
    HomeAssistantService* haService = nullptr;

    StorageHeader header {};
    Summary lastSummary {};
    std::array<TimelineSample, kMaxSamples> nightSamples {};
    NightRecord pendingNightRecord {};
    uint16_t pendingNightSlot = 0;

    // Sleep runtime state
    uint16_t sleepMinutes = 0;
    uint16_t stillMinutes = 0;
    uint16_t minutesSinceHrBurst = 0;
    uint16_t remCooldownMin = 0;
    uint8_t awakeMotionMin = 0;
    uint8_t prevBurstHr = 0;
    uint8_t deepTop3[3] {};
    uint8_t lastMotionScore = 0;
    uint32_t prevMinuteSteps = 0;
    uint32_t lastSleepStepTick = 0;
    uint32_t awakeSnoozeUntilTick = 0;
    uint32_t nextDayCueTick = 0;
    uint8_t sampleCount = 0;
    bool hrBurstActive = false;
    bool cueAbortedThisNight = false;
    bool inRemPhase = false;
    bool preAlarmLightSent = false;
    bool storageInitialized = false;
    uint8_t pendingSaveFlags = 0;
    Prompt pendingPrompt = Prompt::None;

    // Non-blocking haptic pattern state machine: tap - taaaaaaaap - tap - tapadap!
    CueKind activeCue = CueKind::None;
    uint8_t cueStep = 0;
    uint8_t cuePulseMs = kDefaultNightPulseMs;
    bool waitingForCueAck = false;
    uint32_t cueStartMotion = 0;

    // HR burst lock-free accumulators (HeartRateTask -> DisplayApp)
    std::atomic<bool> burstAcceptSamples {false};
    std::atomic<uint32_t> burstHrSum {0};
    std::atomic<uint16_t> burstHrCount {0};
    std::atomic<uint16_t> burstHrMin {0xFFFFu};
    std::atomic<uint16_t> burstHrMax {0};

    uint32_t rngState = 0x1D5EED99u;
  };
}
