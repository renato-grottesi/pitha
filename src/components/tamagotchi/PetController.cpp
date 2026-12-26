#include "components/tamagotchi/PetController.h"

#include <algorithm>
#include <cstring>
#include <FreeRTOS.h>
#include <task.h>
#include <nrf.h>

#include "components/calendar/CalendarController.h"
#include "components/fs/FS.h"

using namespace Pinetime::Controllers;

namespace {
  constexpr const char* kSpeciesNames[PetController::kSpeciesCount] = {
    "Pinekin",
    "Kitsune",
    "Mochi",
    "BitBot",
    "Drake",
    "Owlet",
  };

  inline uint8_t Clamp100(int v) {
    if (v < 0) {
      return 0u;
    }
    if (v > 100) {
      return 100u;
    }
    return static_cast<uint8_t>(v);
  }
}

PetController::PetController(FS& fs) : fs {fs} {
  ResetToDefaultEgg();
}

void PetController::ResetToDefaultEgg() {
  std::memset(&save, 0, sizeof(save));
  save.magic = kSaveMagic;
  save.version = kSaveVersion;
  save.stage = static_cast<uint8_t>(Stage::Egg);
  save.species = 0;
  save.prevSpecies = 0xFFu;
  save.generation = 1u;
  save.food = 80u;
  save.fun = 75u;
  save.fit = 70u;
  save.rest = 90u;
  save.stress = 15u;
  save.baseLifespanDays = 28u;
}

void PetController::Init(uint16_t initBreatheSessions, uint16_t initLucidNights, uint32_t initSteps, uint8_t initDay) {
  seenBreatheSessions = initBreatheSessions;
  seenLucidNights = initLucidNights;
  creditedSteps = initSteps;
  trackedDay = initDay;

  rngState ^= NRF_FICR->DEVICEID[0] ^ (NRF_FICR->DEVICEID[1] << 1);
  if (rngState == 0u) {
    rngState = 0x50495448u;
  }

  ResetToDefaultEgg();

  lfs_file_t file {};
  if (fs.FileOpen(&file, kSavePath, LFS_O_RDONLY) == LFS_ERR_OK) {
    PetSave loaded {};
    const int n = fs.FileRead(&file, reinterpret_cast<uint8_t*>(&loaded), sizeof(loaded));
    fs.FileClose(&file);
    if (n == static_cast<int>(sizeof(loaded)) && loaded.magic == kSaveMagic && loaded.version == kSaveVersion &&
        loaded.stage <= static_cast<uint8_t>(Stage::Dead) && loaded.histCount <= kHistoryCap) {
      const uint32_t crc = CalendarController::Crc32Update(0u, reinterpret_cast<const uint8_t*>(&loaded), offsetof(PetSave, crc32));
      if (crc == loaded.crc32) {
        save = loaded;
        save.species %= kSpeciesCount;
        if (save.generation == 0u) {
          save.generation = 1u;
        }
        if (save.baseLifespanDays < 25u || save.baseLifespanDays > 32u) {
          save.baseLifespanDays = 28u;
        }
      }
    }
  }
  initialized = true;
}

void PetController::FlushPendingSave() {
  if (!pendingSave || !initialized) {
    return;
  }
  save.magic = kSaveMagic;
  save.version = kSaveVersion;
  save.crc32 = CalendarController::Crc32Update(0u, reinterpret_cast<const uint8_t*>(&save), offsetof(PetSave, crc32));

  lfs_file_t file {};
  if (fs.FileOpen(&file, kSavePath, LFS_O_WRONLY | LFS_O_CREAT | LFS_O_TRUNC) != LFS_ERR_OK) {
    return;
  }
  const int written = fs.FileWrite(&file, reinterpret_cast<const uint8_t*>(&save), sizeof(save));
  const int closed = fs.FileClose(&file);
  if (written == static_cast<int>(sizeof(save)) && closed == LFS_ERR_OK) {
    pendingSave = false;
  }
}

void PetController::MarkDirty(bool canAccessFlash) {
  pendingSave = true;
  if (canAccessFlash) {
    FlushPendingSave();
  }
}

uint32_t PetController::NextRand(uint32_t entropy) {
  rngState ^= entropy + 0x9E3779B9u;
  if (rngState == 0u) {
    rngState = 0xA5A5F00Du;
  }
  uint32_t x = rngState;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rngState = x;
  return x;
}

void PetController::HatchEgg(uint32_t nowUnix, uint32_t rngEntropy, bool canAccessFlash) {
  if (GetStage() != Stage::Egg) {
    return;
  }

  const uint32_t r1 = NextRand(nowUnix ^ rngEntropy ^ save.generation);
  uint8_t picked = static_cast<uint8_t>(r1 % kSpeciesCount);
  if (save.prevSpecies < kSpeciesCount && picked == save.prevSpecies) {
    picked = static_cast<uint8_t>((picked + 1u + (NextRand(r1) % (kSpeciesCount - 1u))) % kSpeciesCount);
  }

  const uint32_t r2 = NextRand(r1 ^ 0xB7E15163u);
  save.stage = static_cast<uint8_t>(Stage::Alive);
  save.species = picked;
  save.baseLifespanDays = static_cast<uint8_t>(25u + (r2 % 8u)); // 25..32 base + 0..3 care bonus => 25..35 days (30 +- 5d)
  save.food = 80u;
  save.fun = 75u;
  save.fit = 70u;
  save.rest = 90u;
  save.stress = 15u;
  save.birthUnix = (nowUnix >= kMinValidUnix) ? nowUnix : 0u;
  save.lastTickUnix = (nowUnix >= kMinValidUnix) ? nowUnix : 0u;
  save.deathUnix = 0u;
  save.finalAgeDays = 0u;
  save.deathCause = static_cast<uint8_t>(DeathCause::None);
  save.speciesRaisedMask |= static_cast<uint8_t>(1u << picked);
  save.starveMinutes = 0u;
  save.stressMinutes = 0u;
  save.multiCritMinutes = 0u;
  save.careGoodHours = 0u;
  save.careTotalHours = 0u;
  save.warningSent = 0u;

  MarkDirty(canAccessFlash);
}

void PetController::PrepareNewEgg(bool canAccessFlash) {
  if (GetStage() != Stage::Dead) {
    return;
  }
  save.prevSpecies = save.species;
  if (save.generation < 65535u) {
    ++save.generation;
  }
  save.stage = static_cast<uint8_t>(Stage::Egg);
  save.food = 80u;
  save.fun = 75u;
  save.fit = 70u;
  save.rest = 90u;
  save.stress = 15u;
  save.birthUnix = 0u;
  save.lastTickUnix = 0u;
  save.deathUnix = 0u;
  save.finalAgeDays = 0u;
  save.deathCause = static_cast<uint8_t>(DeathCause::None);
  save.starveMinutes = 0u;
  save.stressMinutes = 0u;
  save.multiCritMinutes = 0u;
  save.careGoodHours = 0u;
  save.careTotalHours = 0u;
  save.warningSent = 0u;

  MarkDirty(canAccessFlash);
}

bool PetController::ManualFeed(bool canAccessFlash) {
  if (GetStage() != Stage::Alive) {
    return false;
  }
  if (save.food > 95u) {
    return false;
  }
  save.food = Clamp100(static_cast<int>(save.food) + 35);
  save.starveMinutes = 0u;
  if (CountCriticalMeters() < 3u) {
    save.multiCritMinutes = 0u;
  }
  if (!IsInDanger() && save.food >= 30u && save.stress <= 70u) {
    save.warningSent = 0u;
  }
  lastFedAnimTick = xTaskGetTickCount();
  MarkDirty(canAccessFlash);
  return true;
}

void PetController::OnCookingTimerDone(bool canAccessFlash) {
  if (GetStage() != Stage::Alive) {
    return;
  }
  save.food = Clamp100(static_cast<int>(save.food) + 50);
  save.starveMinutes = 0u;
  if (CountCriticalMeters() < 3u) {
    save.multiCritMinutes = 0u;
  }
  if (!IsInDanger() && save.food >= 30u && save.stress <= 70u) {
    save.warningSent = 0u;
  }
  lastFedAnimTick = xTaskGetTickCount();
  MarkDirty(canAccessFlash);
}

void PetController::OnPomodoroWorkDone(bool canAccessFlash) {
  if (GetStage() != Stage::Alive) {
    return;
  }
  save.stress = Clamp100(static_cast<int>(save.stress) - 25);
  save.fun = Clamp100(static_cast<int>(save.fun) + 5);
  if (save.stress < 95u) {
    save.stressMinutes = 0u;
  }
  if (CountCriticalMeters() < 3u) {
    save.multiCritMinutes = 0u;
  }
  if (!IsInDanger() && save.food >= 30u && save.stress <= 70u) {
    save.warningSent = 0u;
  }
  MarkDirty(canAccessFlash);
}

void PetController::OnGamePlaySlice(bool firstSliceInSession, bool canAccessFlash) {
  if (GetStage() != Stage::Alive) {
    return;
  }
  const int funGain = firstSliceInSession ? 15 : 10;
  save.fun = Clamp100(static_cast<int>(save.fun) + funGain);
  if (firstSliceInSession) {
    save.stress = Clamp100(static_cast<int>(save.stress) - 3);
    if (save.stress < 95u) {
      save.stressMinutes = 0u;
    }
  }
  if (CountCriticalMeters() < 3u) {
    save.multiCritMinutes = 0u;
  }
  MarkDirty(canAccessFlash);
}

void PetController::PollSensorsAndSessions(uint16_t totalBreatheSessions,
                                           uint16_t lastBreatheSec,
                                           uint8_t lastCalmScore,
                                           uint16_t totalLucidNights,
                                           uint16_t lastSleepMin,
                                           uint32_t todaySteps,
                                           uint8_t currentDay,
                                           uint8_t liveHrBpm,
                                           bool hrActivelyRunning,
                                           uint32_t nowTick,
                                           bool canAccessFlash) {
  bool changed = false;

  // Keep baselines synchronized even while Egg/Dead so hatching doesn't replay old counters
  if (currentDay != trackedDay || todaySteps < creditedSteps) {
    trackedDay = currentDay;
    creditedSteps = 0u;
  }

  if (GetStage() != Stage::Alive) {
    seenBreatheSessions = totalBreatheSessions;
    seenLucidNights = totalLucidNights;
    creditedSteps = todaySteps;
    return;
  }

  // 1. Breathe Meditation completed (app OR 4m overnight double-press sleep meditation) -> lowers STRESS
  if (totalBreatheSessions > seenBreatheSessions) {
    seenBreatheSessions = totalBreatheSessions;
    const int durMin = std::max(1, static_cast<int>((lastBreatheSec + 30u) / 60u));
    const int relief = std::clamp(23 + durMin * 2 + static_cast<int>(lastCalmScore) / 12, 25, 45);
    save.stress = Clamp100(static_cast<int>(save.stress) - relief);
    save.rest = Clamp100(static_cast<int>(save.rest) + 6);
    if (save.stress < 95u) {
      save.stressMinutes = 0u;
    }
    changed = true;
  } else if (totalBreatheSessions < seenBreatheSessions) {
    seenBreatheSessions = totalBreatheSessions;
  }

  // 2. Lucid Sleep wake-up -> morning REST recovery
  if (totalLucidNights > seenLucidNights) {
    seenLucidNights = totalLucidNights;
    const int sleepBoost = std::clamp(static_cast<int>(lastSleepMin) / 10, 20, 50);
    save.rest = Clamp100(static_cast<int>(save.rest) + sleepBoost);
    save.stress = Clamp100(static_cast<int>(save.stress) - 10);
    if (save.stress < 95u) {
      save.stressMinutes = 0u;
    }
    changed = true;
  } else if (totalLucidNights < seenLucidNights) {
    seenLucidNights = totalLucidNights;
  }

  // 3. Steps -> +10 FIT per 500 steps
  if (todaySteps >= creditedSteps + 500u) {
    const uint32_t chunks = (todaySteps - creditedSteps) / 500u;
    creditedSteps += chunks * 500u;
    const int fitGain = static_cast<int>(std::min<uint32_t>(chunks, 10u)) * 10;
    const int stressRelief = static_cast<int>(std::min<uint32_t>(chunks, 5u)) * 2;
    save.fit = Clamp100(static_cast<int>(save.fit) + fitGain);
    save.stress = Clamp100(static_cast<int>(save.stress) - stressRelief);
    if (save.stress < 95u) {
      save.stressMinutes = 0u;
    }
    changed = true;
  }

  // 4. Active HeartRate burst -> +8..+14 FIT (rate-limited once per 15 min)
  if (hrActivelyRunning && liveHrBpm >= 48u) {
    if (hrCreditArmed || (nowTick - lastHrCreditTick) >= pdMS_TO_TICKS(15 * 60 * 1000)) {
      hrCreditArmed = false;
      lastHrCreditTick = nowTick;
      const int gain = (liveHrBpm >= 100u) ? 14 : 8;
      save.fit = Clamp100(static_cast<int>(save.fit) + gain);
      changed = true;
    }
  }

  if (changed) {
    if (CountCriticalMeters() < 3u) {
      save.multiCritMinutes = 0u;
    }
    if (!IsInDanger() && save.food >= 30u && save.stress <= 70u) {
      save.warningSent = 0u;
    }
    MarkDirty(canAccessFlash);
  }
}

uint8_t PetController::CountCriticalMeters() const {
  uint8_t crit = 0u;
  if (save.food == 0u) {
    ++crit;
  }
  if (save.fun == 0u) {
    ++crit;
  }
  if (save.fit == 0u) {
    ++crit;
  }
  if (save.rest == 0u) {
    ++crit;
  }
  if (save.stress >= 90u) {
    ++crit;
  }
  return crit;
}

bool PetController::IsInDanger() const {
  if (GetStage() != Stage::Alive) {
    return false;
  }
  return (save.food <= 15u) || (save.stress >= 85u) || (CountCriticalMeters() >= 3u);
}

bool PetController::IsSleepingNow(uint8_t localHour, bool lucidSleeping) const {
  if (lucidSleeping) {
    return true;
  }
  // Night Owl (Owlet) stays up slightly later until midnight; others doze 23:00..06:59
  if (GetSpecies() == Species::Owlet) {
    return (localHour < 7u);
  }
  return (localHour >= 23u || localHour < 7u);
}

uint8_t PetController::GetMaxLifespanDays() const {
  const uint8_t base = std::clamp<uint8_t>(save.baseLifespanDays, 25u, 32u);
  uint8_t bonus = 0u;
  if (save.careTotalHours >= 24u) {
    const uint32_t pct = (static_cast<uint32_t>(save.careGoodHours) * 100u) / save.careTotalHours;
    if (pct >= 82u) {
      bonus = 3u;
    } else if (pct >= 62u) {
      bonus = 2u;
    } else if (pct >= 42u) {
      bonus = 1u;
    }
  }
  return static_cast<uint8_t>(std::clamp<int>(static_cast<int>(base) + bonus, 25, 35));
}

uint8_t PetController::GetAgeDays(uint32_t nowUnix) const {
  if (GetStage() == Stage::Egg) {
    return 0u;
  }
  if (GetStage() == Stage::Dead) {
    return save.finalAgeDays;
  }
  if (save.birthUnix < kMinValidUnix || nowUnix <= save.birthUnix) {
    return 0u;
  }
  const uint32_t days = (nowUnix - save.birthUnix) / 86400u;
  return static_cast<uint8_t>(std::min<uint32_t>(days, 99u));
}

PetController::Mood PetController::GetMood(uint8_t localHour, bool lucidSleeping) const {
  if (IsSleepingNow(localHour, lucidSleeping)) {
    return Mood::Sleeping;
  }
  if (IsInDanger()) {
    return Mood::Critical;
  }
  if (save.stress >= 68u) {
    return Mood::Stressed;
  }
  if (save.food < 30u) {
    return Mood::Hungry;
  }
  if (save.food >= 60u && save.fun >= 55u && save.rest >= 50u && save.stress <= 35u) {
    return Mood::Happy;
  }
  return Mood::Normal;
}

uint8_t PetController::CountSpeciesRaised() const {
  uint8_t cnt = 0u;
  for (uint8_t i = 0u; i < kSpeciesCount; ++i) {
    if ((save.speciesRaisedMask & (1u << i)) != 0u) {
      ++cnt;
    }
  }
  return cnt;
}

void PetController::TriggerDeath(DeathCause cause, uint8_t ageDays, uint32_t nowUnix) {
  save.stage = static_cast<uint8_t>(Stage::Dead);
  save.deathCause = static_cast<uint8_t>(cause);
  save.finalAgeDays = ageDays;
  save.deathUnix = nowUnix;
  if (ageDays > save.bestAgeDays) {
    save.bestAgeDays = ageDays;
  }

  // Shift memorial ring right so history[0] is always the most recent pet
  const uint8_t newCount = std::min<uint8_t>(static_cast<uint8_t>(save.histCount + 1u), kHistoryCap);
  for (int i = static_cast<int>(kHistoryCap) - 1; i > 0; --i) {
    save.history[i] = save.history[i - 1];
  }
  save.history[0] = MemorialEntry {
    save.species,
    static_cast<uint8_t>(cause),
    ageDays,
    static_cast<uint8_t>(std::min<uint16_t>(save.generation, 255u)),
  };
  save.histCount = newCount;
}

bool PetController::UpdateSimulation(uint32_t nowUnix, uint8_t localHour, bool lucidSleeping, bool canAccessFlash) {
  if (GetStage() != Stage::Alive || nowUnix < kMinValidUnix) {
    return false;
  }

  bool dirty = false;
  if (save.birthUnix < kMinValidUnix) {
    save.birthUnix = nowUnix;
    dirty = true;
  }
  if (save.lastTickUnix < kMinValidUnix) {
    save.lastTickUnix = nowUnix;
    dirty = true;
  }

  if (nowUnix < save.lastTickUnix) {
    // Clock was adjusted backwards slightly: realign tick cursor safely
    save.lastTickUnix = nowUnix;
    MarkDirty(canAccessFlash);
    return false;
  }

  // Check natural Old-Age passing first (25..35 days = 30 +- 5 days)
  const uint8_t maxDays = GetMaxLifespanDays();
  if (nowUnix >= save.birthUnix + static_cast<uint32_t>(maxDays) * 86400u) {
    TriggerDeath(DeathCause::OldAge, maxDays, nowUnix);
    MarkDirty(canAccessFlash);
    return false;
  }

  constexpr uint32_t kQuantumSec = 900u; // 15 minutes
  const uint32_t elapsed = nowUnix - save.lastTickUnix;
  const uint32_t rawQuanta = elapsed / kQuantumSec;
  if (rawQuanta == 0u) {
    if (dirty) {
      MarkDirty(canAccessFlash);
    }
    return false;
  }

  // Cap catch-up loop to 48 hours (192 quanta) so any long power-off finishes in microseconds
  const uint32_t simQuanta = std::min<uint32_t>(rawQuanta, 192u);
  const uint32_t simStartUnix = nowUnix - simQuanta * kQuantumSec;
  save.lastTickUnix = save.lastTickUnix + rawQuanta * kQuantumSec;
  dirty = true;

  for (uint32_t q = 0u; q < simQuanta; ++q) {
    const uint32_t qUnix = simStartUnix + (q + 1u) * kQuantumSec;
    const uint8_t qHour = static_cast<uint8_t>((qUnix % 86400u) / 3600u);
    const uint8_t slot4 = static_cast<uint8_t>((qUnix / kQuantumSec) & 3u); // 0..3 within each hour
    const bool sleeping = (lucidSleeping && q + 1u == simQuanta) || IsSleepingNow(qHour, false);

    if (sleeping) {
      save.rest = Clamp100(static_cast<int>(save.rest) + 3); // +12 / hr
      if ((slot4 & 1u) == 0u) {
        save.stress = Clamp100(static_cast<int>(save.stress) - 1); // -2 / hr
      }
      if (slot4 == 0u) {
        save.food = Clamp100(static_cast<int>(save.food) - 1); // -1 / hr overnight
      }
    } else {
      save.food = Clamp100(static_cast<int>(save.food) - 1); // -4 / hr
      save.rest = Clamp100(static_cast<int>(save.rest) - 1); // -4 / hr
      if (slot4 != 3u) {
        save.fun = Clamp100(static_cast<int>(save.fun) - 1);       // -3 / hr
        save.stress = Clamp100(static_cast<int>(save.stress) + 1); // +3 / hr
      }
      if ((slot4 & 1u) == 0u) {
        save.fit = Clamp100(static_cast<int>(save.fit) - 1); // -2 / hr
        if (save.food < 25u || save.rest < 25u) {
          save.stress = Clamp100(static_cast<int>(save.stress) + 1); // +2 / hr extra when hungry/exhausted
        }
      }
    }

    // Track lifelong care quality once per hour for +0..+3 lifespan bonus days
    if (slot4 == 0u && save.careTotalHours < 60000u) {
      ++save.careTotalHours;
      if (save.food >= 40u && save.fun >= 35u && save.rest >= 35u && save.stress <= 55u) {
        ++save.careGoodHours;
      }
    }

    // Natural old-age check inside simulation
    const uint8_t curMaxDays = GetMaxLifespanDays();
    if (qUnix >= save.birthUnix + static_cast<uint32_t>(curMaxDays) * 86400u) {
      TriggerDeath(DeathCause::OldAge, curMaxDays, qUnix);
      MarkDirty(canAccessFlash);
      return false;
    }

    // Neglect death timers
    if (save.food == 0u) {
      save.starveMinutes = static_cast<uint16_t>(std::min<uint32_t>(save.starveMinutes + 15u, 10000u));
    } else {
      save.starveMinutes = 0u;
    }

    if (save.stress >= 95u) {
      save.stressMinutes = static_cast<uint16_t>(std::min<uint32_t>(save.stressMinutes + 15u, 10000u));
    } else {
      save.stressMinutes = 0u;
    }

    if (CountCriticalMeters() >= 3u) {
      save.multiCritMinutes = static_cast<uint16_t>(std::min<uint32_t>(save.multiCritMinutes + 15u, 10000u));
    } else {
      save.multiCritMinutes = 0u;
    }

    const uint8_t curAge = GetAgeDays(qUnix);
    if (save.starveMinutes >= 24u * 60u) {
      TriggerDeath(DeathCause::Starved, curAge, qUnix);
      MarkDirty(canAccessFlash);
      return false;
    }
    if (save.stressMinutes >= 36u * 60u) {
      TriggerDeath(DeathCause::Burnout, curAge, qUnix);
      MarkDirty(canAccessFlash);
      return false;
    }
    if (save.multiCritMinutes >= 18u * 60u) {
      TriggerDeath(DeathCause::Neglected, curAge, qUnix);
      MarkDirty(canAccessFlash);
      return false;
    }
  }

  bool fireRescueAlert = false;
  if (IsInDanger()) {
    if (save.warningSent == 0u && !IsSleepingNow(localHour, lucidSleeping)) {
      save.warningSent = 1u;
      fireRescueAlert = true;
    }
  } else if (save.food >= 30u && save.stress <= 70u && CountCriticalMeters() == 0u) {
    save.warningSent = 0u;
  }

  if (dirty) {
    MarkDirty(canAccessFlash);
  }
  return fireRescueAlert;
}

const char* PetController::SpeciesName(Species s) {
  const auto idx = static_cast<uint8_t>(s);
  return kSpeciesNames[idx < kSpeciesCount ? idx : 0u];
}

const char* PetController::CauseText(DeathCause c) {
  switch (c) {
    case DeathCause::OldAge:
      return "Old age";
    case DeathCause::Starved:
      return "Starved";
    case DeathCause::Burnout:
      return "Burnout";
    case DeathCause::Neglected:
      return "Neglected";
    default:
      return "";
  }
}
