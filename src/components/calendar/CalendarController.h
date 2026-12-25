#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <FreeRTOS.h>
#include <semphr.h>
#include "components/ble/NotificationManager.h"
#include "components/fs/FS.h"

namespace Pinetime {
  namespace Controllers {
    class CalendarController {
    public:
      static constexpr const char* kCalPath = "/calendar.dat";
      static constexpr uint32_t kCalMagic = 0x314C4143u; // "CAL1" in little-endian
      static constexpr uint8_t kCalVersion = 1;
      static constexpr uint16_t kMaxEvents = 256;
      static constexpr uint8_t kMaxCachedReminders = 8;
      static constexpr uint8_t kMaxFiredHistory = 8;

      static constexpr uint8_t kFlagAllDay = 0x01;
      static constexpr uint8_t kFlagNoReminder = 0x02;
      static constexpr uint8_t kReminderDisabled = 0xFF;

      struct __attribute__((packed)) CalHeader {
        uint32_t magic;
        uint8_t version;
        uint8_t reserved;
        uint16_t count;
        uint32_t syncEpoch;
        uint32_t payloadCrc32;
      };
      static_assert(sizeof(CalHeader) == 16, "CalHeader must be 16 bytes");

      struct __attribute__((packed)) CalEvent {
        uint32_t startEpoch;
        uint16_t durationMin;
        uint8_t flags;
        uint8_t reminderMin;
        char title[36];
        char location[20];
      };
      static_assert(sizeof(CalEvent) == 64, "CalEvent must be 64 bytes");

      explicit CalendarController(FS& fs);

      void Init();
      void SetTransferInProgress(bool active);
      bool IsTransferInProgress() const {
        return transferInProgress.load(std::memory_order_acquire);
      }

      void ReloadFromFlash(uint32_t nowEpoch);
      bool NeedsDiskRefill() const;
      bool CheckReminders(uint32_t nowEpoch, bool h12, NotificationManager& notificationManager);

      bool IsValid() const {
        return validFile.load(std::memory_order_acquire);
      }

      uint16_t EventCount() const {
        return totalEvents.load(std::memory_order_acquire);
      }

      uint32_t SyncEpoch() const {
        return lastSyncEpoch.load(std::memory_order_acquire);
      }

      uint32_t GetVersion() const {
        return dataVersion.load(std::memory_order_acquire);
      }

      // Streams events from /calendar.dat in 4-event stack chunks under mutex.
      // Stops automatically when stopAtEpoch != 0 && ev.startEpoch >= stopAtEpoch, or when visitor returns false.
      using EventVisitor = bool (*)(uint16_t idx, const CalEvent& ev, void* ctx);
      bool ScanEvents(uint32_t stopAtEpoch, EventVisitor visitor, void* ctx) const;

      // Shared calendar date/time & CRC32 utilities (local wall-clock Unix seconds)
      static uint32_t Crc32Update(uint32_t crc, const uint8_t* data, size_t len);
      static uint32_t HashTitle(const char* title);
      static bool EventOverlapsWindow(const CalEvent& ev, uint32_t winStart, uint32_t winEnd);
      static uint32_t EventEndEpoch(const CalEvent& ev);

      static uint32_t DaysFromCivil(int32_t y, int32_t m, int32_t d);
      static void CivilFromDays(uint32_t daysSince1970, uint16_t& year, uint8_t& month, uint8_t& day);
      static uint8_t DaysInMonth(uint16_t year, uint8_t month);
      static uint8_t DayOfWeekMon0(uint32_t epochDay);
      static uint8_t IsoWeekNumber(uint32_t epochDay);
      static void EpochToLocalHM(uint32_t epochSec, uint8_t& hour, uint8_t& minute);
      static void FormatTime(uint8_t hour, uint8_t minute, bool h12, char* out, size_t outCap);
      static const char* MonthShortUpper(uint8_t month);
      static const char* DowShort3Upper(uint8_t dowMon0);
      static const char* DowShort2Upper(uint8_t dowMon0);

    private:
      struct CachedReminder {
        uint32_t triggerEpoch;
        uint32_t startEpoch;
        uint32_t titleHash;
        uint8_t reminderMin;
        char title[36];
        char location[20];
      };

      struct FiredKey {
        uint32_t startEpoch;
        uint32_t titleHash;
      };

      bool HasFired(uint32_t startEpoch, uint32_t titleHash) const;
      void RecordFired(uint32_t startEpoch, uint32_t titleHash);

      FS& fs;
      mutable SemaphoreHandle_t mutex = nullptr;

      CachedReminder cached[kMaxCachedReminders] {};
      uint8_t cachedCount = 0;
      bool hasMoreOnDisk = false;

      FiredKey firedRing[kMaxFiredHistory] {};
      uint8_t firedCount = 0;
      uint8_t firedWriteIdx = 0;

      std::atomic<bool> transferInProgress {false};
      std::atomic<bool> validFile {false};
      std::atomic<uint16_t> totalEvents {0};
      std::atomic<uint32_t> lastSyncEpoch {0};
      std::atomic<uint32_t> dataVersion {1};
    };
  }
}
