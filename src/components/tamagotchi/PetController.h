#pragma once

#include <cstddef>
#include <cstdint>

namespace Pinetime {
  namespace Controllers {
    class FS;

    class PetController {
    public:
      static constexpr const char* kSavePath = "/pet.dat";
      static constexpr uint32_t kSaveMagic = 0x31544550u; // "PET1"
      static constexpr uint8_t kSaveVersion = 1;
      static constexpr uint8_t kSpeciesCount = 6;
      static constexpr uint8_t kHistoryCap = 4;

      enum class Stage : uint8_t {
        Egg = 0,
        Alive = 1,
        Dead = 2,
      };

      enum class Species : uint8_t {
        Pinekin = 0,
        Kitsune = 1,
        Mochi = 2,
        BitBot = 3,
        Drake = 4,
        Owlet = 5,
      };

      enum class Mood : uint8_t {
        Happy = 0,
        Normal = 1,
        Hungry = 2,
        Stressed = 3,
        Sleeping = 4,
        Critical = 5,
      };

      enum class DeathCause : uint8_t {
        None = 0,
        OldAge = 1,
        Starved = 2,
        Burnout = 3,
        Neglected = 4,
      };

      struct __attribute__((packed)) MemorialEntry {
        uint8_t species;
        uint8_t cause;
        uint8_t daysLived;
        uint8_t generation;
      };
      static_assert(sizeof(MemorialEntry) == 4, "MemorialEntry must be 4 bytes");

      struct __attribute__((packed)) PetSave {
        uint32_t magic;
        uint8_t version;
        uint8_t stage;
        uint8_t species;
        uint8_t prevSpecies;
        uint16_t generation;
        uint8_t food;
        uint8_t fun;
        uint8_t fit;
        uint8_t rest;
        uint8_t stress;
        uint8_t baseLifespanDays;
        uint32_t birthUnix;
        uint32_t lastTickUnix;
        uint32_t deathUnix;
        uint8_t finalAgeDays;
        uint8_t deathCause;
        uint8_t bestAgeDays;
        uint8_t speciesRaisedMask;
        uint16_t starveMinutes;
        uint16_t stressMinutes;
        uint16_t multiCritMinutes;
        uint16_t careGoodHours;
        uint16_t careTotalHours;
        uint8_t warningSent;
        uint8_t histCount;
        MemorialEntry history[kHistoryCap];
        uint32_t crc32;
      };
      static_assert(sizeof(PetSave) == 64, "PetSave must be 64 bytes");

      explicit PetController(FS& fs);

      void Init(uint16_t initBreatheSessions, uint16_t initLucidNights, uint32_t initSteps, uint8_t initDay);
      void FlushPendingSave();

      // Lifecycle actions
      void HatchEgg(uint32_t nowUnix, uint32_t rngEntropy, bool canAccessFlash);
      void PrepareNewEgg(bool canAccessFlash);
      bool ManualFeed(bool canAccessFlash); // false if already > 95 ("Already full!")

      // System-wide passive & active watch event hooks
      void OnCookingTimerDone(bool canAccessFlash);
      void OnPomodoroWorkDone(bool canAccessFlash);
      void OnGamePlaySlice(bool firstSliceInSession, bool canAccessFlash);
      void PollSensorsAndSessions(uint16_t totalBreatheSessions,
                                  uint16_t lastBreatheSec,
                                  uint8_t lastCalmScore,
                                  uint16_t totalLucidNights,
                                  uint16_t lastSleepMin,
                                  uint32_t todaySteps,
                                  uint8_t currentDay,
                                  uint8_t liveHrBpm,
                                  bool hrActivelyRunning,
                                  uint32_t nowTick,
                                  bool canAccessFlash);

      // Periodic 15-min / hourly simulation step. Returns true if a new danger rescue alert should fire.
      bool UpdateSimulation(uint32_t nowUnix, uint8_t localHour, bool lucidSleeping, bool canAccessFlash);

      // Read-only state queries
      const PetSave& GetSave() const {
        return save;
      }

      Stage GetStage() const {
        return static_cast<Stage>(save.stage);
      }

      Species GetSpecies() const {
        return static_cast<Species>(save.species % kSpeciesCount);
      }

      DeathCause GetDeathCause() const {
        return static_cast<DeathCause>(save.deathCause);
      }

      uint8_t GetAgeDays(uint32_t nowUnix) const;
      uint8_t GetMaxLifespanDays() const;
      Mood GetMood(uint8_t localHour, bool lucidSleeping) const;
      bool IsSleepingNow(uint8_t localHour, bool lucidSleeping) const;
      bool IsInDanger() const;
      uint8_t CountSpeciesRaised() const;

      uint32_t LastFedTick() const {
        return lastFedAnimTick;
      }

      static const char* SpeciesName(Species s);
      static const char* CauseText(DeathCause c);

    private:
      static constexpr uint32_t kMinValidUnix = 1700000000u; // 2023-11-14

      void ResetToDefaultEgg();
      void MarkDirty(bool canAccessFlash);
      uint8_t CountCriticalMeters() const;
      void TriggerDeath(DeathCause cause, uint8_t ageDays, uint32_t nowUnix);
      uint32_t NextRand(uint32_t entropy);

      FS& fs;
      PetSave save {};
      bool initialized = false;
      bool pendingSave = false;

      uint16_t seenBreatheSessions = 0;
      uint16_t seenLucidNights = 0;
      uint32_t creditedSteps = 0;
      uint8_t trackedDay = 0;
      uint32_t lastHrCreditTick = 0;
      bool hrCreditArmed = true;
      uint32_t lastFedAnimTick = 0;
      uint32_t rngState = 0x50495448u;
    };
  }
}
