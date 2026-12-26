#include "components/calendar/CalendarController.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

using namespace Pinetime::Controllers;

namespace {
  constexpr const char* kMonthsUpper[13] = {
    "---", "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
  constexpr const char* kDow3Upper[7] = {"MON", "TUE", "WED", "THU", "FRI", "SAT", "SUN"};
  constexpr const char* kDow2Upper[7] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
}

CalendarController::CalendarController(FS& fs) : fs {fs} {
}

void CalendarController::Init() {
  if (mutex == nullptr) {
    mutex = xSemaphoreCreateMutex();
  }
}

void CalendarController::SetTransferInProgress(bool active) {
  transferInProgress.store(active, std::memory_order_release);
}

uint32_t CalendarController::Crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
  crc = ~crc;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (uint8_t b = 0; b < 8; ++b) {
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
  }
  return ~crc;
}

uint32_t CalendarController::HashTitle(const char* title) {
  uint32_t h = 2166136261u;
  if (title != nullptr) {
    for (size_t i = 0; i < 36 && title[i] != '\0'; ++i) {
      h ^= static_cast<uint8_t>(title[i]);
      h *= 16777619u;
    }
  }
  return h;
}

uint32_t CalendarController::EventEndEpoch(const CalEvent& ev) {
  const uint32_t durSec = (ev.durationMin > 0) ? (static_cast<uint32_t>(ev.durationMin) * 60u) : 60u;
  return ev.startEpoch + durSec;
}

bool CalendarController::EventOverlapsWindow(const CalEvent& ev, uint32_t winStart, uint32_t winEnd) {
  if (ev.startEpoch >= winEnd) {
    return false;
  }
  if (ev.durationMin == 0) {
    return ev.startEpoch >= winStart;
  }
  const uint32_t evEnd = ev.startEpoch + static_cast<uint32_t>(ev.durationMin) * 60u;
  return evEnd > winStart;
}

uint32_t CalendarController::DaysFromCivil(int32_t y, int32_t m, int32_t d) {
  if (y < 1970 || m < 1 || m > 12 || d < 1 || d > 31) {
    return 0;
  }
  y -= (m <= 2) ? 1 : 0;
  const int32_t era = (y >= 0 ? y : y - 399) / 400;
  const uint32_t yoe = static_cast<uint32_t>(y - era * 400);
  const uint32_t doy = (153u * static_cast<uint32_t>(m + (m > 2 ? -3 : 9)) + 2u) / 5u + static_cast<uint32_t>(d) - 1u;
  const uint32_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
  return static_cast<uint32_t>(era * 146097 + static_cast<int32_t>(doe) - 719468);
}

void CalendarController::CivilFromDays(uint32_t daysSince1970, uint16_t& year, uint8_t& month, uint8_t& day) {
  const uint32_t z = daysSince1970 + 719468u;
  const uint32_t era = z / 146097u;
  const uint32_t doe = z - era * 146097u;
  const uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
  const uint32_t y = yoe + era * 400u;
  const uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
  const uint32_t mp = (5u * doy + 2u) / 153u;
  const uint32_t d = doy - (153u * mp + 2u) / 5u + 1u;
  const uint32_t m = (mp < 10u) ? (mp + 3u) : (mp - 9u);
  year = static_cast<uint16_t>(y + (m <= 2u ? 1u : 0u));
  month = static_cast<uint8_t>(m);
  day = static_cast<uint8_t>(d);
}

uint8_t CalendarController::DaysInMonth(uint16_t year, uint8_t month) {
  static constexpr uint8_t kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12) {
    return 30;
  }
  if (month == 2) {
    const bool leap = (year % 4u == 0u) && ((year % 100u != 0u) || (year % 400u == 0u));
    return leap ? 29 : 28;
  }
  return kDays[month - 1];
}

uint8_t CalendarController::DayOfWeekMon0(uint32_t epochDay) {
  return static_cast<uint8_t>((epochDay + 3u) % 7u);
}

uint8_t CalendarController::IsoWeekNumber(uint32_t epochDay) {
  if (epochDay < 4u) {
    return 1u;
  }
  const uint32_t mon = epochDay - DayOfWeekMon0(epochDay);
  const uint32_t thu = mon + 3u;
  uint16_t y = 0;
  uint8_t m = 0;
  uint8_t d = 0;
  CivilFromDays(thu, y, m, d);
  const uint32_t jan1 = DaysFromCivil(y, 1, 1);
  return static_cast<uint8_t>(((thu - jan1) / 7u) + 1u);
}

void CalendarController::EpochToLocalHM(uint32_t epochSec, uint8_t& hour, uint8_t& minute) {
  const uint32_t secOfDay = epochSec % 86400u;
  hour = static_cast<uint8_t>(secOfDay / 3600u);
  minute = static_cast<uint8_t>((secOfDay % 3600u) / 60u);
}

void CalendarController::FormatTime(uint8_t hour, uint8_t minute, bool h12, char* out, size_t outCap) {
  if (out == nullptr || outCap == 0) {
    return;
  }
  const unsigned h = static_cast<unsigned>(hour % 24u);
  const unsigned m = static_cast<unsigned>(minute % 60u);
  if (h12) {
    const unsigned hDisp = (h % 12u == 0u) ? 12u : (h % 12u);
    const char* suffix = (h < 12u) ? "AM" : "PM";
    std::snprintf(out, outCap, "%u:%02u%s", hDisp, m, suffix);
  } else {
    std::snprintf(out, outCap, "%02u:%02u", h, m);
  }
}

const char* CalendarController::MonthShortUpper(uint8_t month) {
  return (month >= 1 && month <= 12) ? kMonthsUpper[month] : kMonthsUpper[0];
}

const char* CalendarController::DowShort3Upper(uint8_t dowMon0) {
  return kDow3Upper[dowMon0 % 7u];
}

const char* CalendarController::DowShort2Upper(uint8_t dowMon0) {
  return kDow2Upper[dowMon0 % 7u];
}

bool CalendarController::HasFired(uint32_t startEpoch, uint32_t titleHash) const {
  for (uint8_t i = 0; i < firedCount; ++i) {
    if (firedRing[i].startEpoch == startEpoch && firedRing[i].titleHash == titleHash) {
      return true;
    }
  }
  return false;
}

void CalendarController::RecordFired(uint32_t startEpoch, uint32_t titleHash) {
  if (HasFired(startEpoch, titleHash)) {
    return;
  }
  firedRing[firedWriteIdx] = {startEpoch, titleHash};
  firedWriteIdx = static_cast<uint8_t>((firedWriteIdx + 1u) % kMaxFiredHistory);
  if (firedCount < kMaxFiredHistory) {
    ++firedCount;
  }
}

bool CalendarController::NeedsDiskRefill() const {
  return !IsTransferInProgress() && validFile.load(std::memory_order_acquire) && cachedCount == 0 && hasMoreOnDisk;
}

bool CalendarController::ScanEvents(uint32_t stopAtEpoch, EventVisitor visitor, void* ctx) const {
  if (visitor == nullptr || !IsValid() || IsTransferInProgress()) {
    return false;
  }
  if (EventCount() == 0) {
    return true;
  }
  if (mutex != nullptr) {
    xSemaphoreTake(mutex, portMAX_DELAY);
  }
  bool ok = false;
  if (!IsTransferInProgress()) {
    lfs_file_t file {};
    if (fs.FileOpen(&file, kCalPath, LFS_O_RDONLY) == LFS_ERR_OK) {
      CalHeader hdr {};
      if (fs.FileRead(&file, reinterpret_cast<uint8_t*>(&hdr), sizeof(hdr)) == static_cast<int>(sizeof(hdr)) &&
          hdr.magic == kCalMagic && hdr.version == kCalVersion && hdr.count <= kMaxEvents) {
        ok = true;
        const uint16_t limit = hdr.count;
        CalEvent ev {};
        for (uint16_t idx = 0; idx < limit; ++idx) {
          if (fs.FileRead(&file, reinterpret_cast<uint8_t*>(&ev), sizeof(ev)) != static_cast<int>(sizeof(ev))) {
            ok = false;
            break;
          }
          ev.title[sizeof(ev.title) - 1] = '\0';
          ev.location[sizeof(ev.location) - 1] = '\0';
          if (stopAtEpoch != 0 && ev.startEpoch >= stopAtEpoch) {
            break;
          }
          if (!visitor(idx, ev, ctx)) {
            break;
          }
        }
      }
      fs.FileClose(&file);
    }
  }
  if (mutex != nullptr) {
    xSemaphoreGive(mutex);
  }
  return ok;
}

void CalendarController::ReloadFromFlash(uint32_t nowEpoch) {
  if (IsTransferInProgress()) {
    return;
  }
  if (mutex != nullptr) {
    xSemaphoreTake(mutex, portMAX_DELAY);
  }

  cachedCount = 0;
  hasMoreOnDisk = false;
  bool fileOk = false;
  uint16_t countOut = 0;
  uint32_t syncOut = 0;

  if (!IsTransferInProgress()) {
    lfs_file_t file {};
    if (fs.FileOpen(&file, kCalPath, LFS_O_RDONLY) == LFS_ERR_OK) {
      CalHeader hdr {};
      if (fs.FileRead(&file, reinterpret_cast<uint8_t*>(&hdr), sizeof(hdr)) == static_cast<int>(sizeof(hdr)) &&
          hdr.magic == kCalMagic && hdr.version == kCalVersion && hdr.count <= kMaxEvents) {
        uint32_t crc = 0;
        bool readOk = true;
        CalEvent ev {};

        for (uint16_t idx = 0; idx < hdr.count; ++idx) {
          if (fs.FileRead(&file, reinterpret_cast<uint8_t*>(&ev), sizeof(ev)) != static_cast<int>(sizeof(ev))) {
            readOk = false;
            break;
          }
          crc = Crc32Update(crc, reinterpret_cast<const uint8_t*>(&ev), sizeof(ev));

          if (nowEpoch > 0) {
            ev.title[sizeof(ev.title) - 1] = '\0';
            ev.location[sizeof(ev.location) - 1] = '\0';

            if (ev.reminderMin == kReminderDisabled || (ev.flags & (kFlagAllDay | kFlagNoReminder)) != 0) {
              continue;
            }
            if (nowEpoch >= ev.startEpoch + 60u) {
              continue;
            }
            const uint32_t tHash = HashTitle(ev.title);
            if (HasFired(ev.startEpoch, tHash)) {
              continue;
            }
            if (cachedCount < kMaxCachedReminders) {
              const uint32_t leadSec = static_cast<uint32_t>(ev.reminderMin) * 60u;
              CachedReminder& slot = cached[cachedCount++];
              slot.triggerEpoch = (ev.startEpoch > leadSec) ? (ev.startEpoch - leadSec) : 0u;
              slot.startEpoch = ev.startEpoch;
              slot.titleHash = tHash;
              slot.reminderMin = ev.reminderMin;
              std::memcpy(slot.title, ev.title, sizeof(slot.title));
              slot.title[sizeof(slot.title) - 1] = '\0';
              std::memcpy(slot.location, ev.location, sizeof(slot.location));
              slot.location[sizeof(slot.location) - 1] = '\0';
            } else {
              hasMoreOnDisk = true;
            }
          }
        }

        uint8_t trailingByte = 0;
        if (readOk && fs.FileRead(&file, &trailingByte, 1) == 0 && crc == hdr.payloadCrc32) {
          fileOk = true;
          countOut = hdr.count;
          syncOut = hdr.syncEpoch;
          if (nowEpoch == 0 && hdr.count > 0) {
            // Clock not yet synced; mark for refill once valid time arrives
            hasMoreOnDisk = true;
          }
        } else {
          cachedCount = 0;
          hasMoreOnDisk = false;
        }
      }
      fs.FileClose(&file);
    }
  }

  validFile.store(fileOk, std::memory_order_relaxed);
  totalEvents.store(countOut, std::memory_order_relaxed);
  lastSyncEpoch.store(syncOut, std::memory_order_relaxed);
  dataVersion.fetch_add(1u, std::memory_order_release);

  if (mutex != nullptr) {
    xSemaphoreGive(mutex);
  }
}

bool CalendarController::CheckReminders(uint32_t nowEpoch, bool h12, NotificationManager& notificationManager) {
  if (nowEpoch == 0 || cachedCount == 0) {
    return false;
  }

  bool firedAny = false;
  uint8_t writeOut = 0;

  for (uint8_t i = 0; i < cachedCount; ++i) {
    const CachedReminder& rem = cached[i];

    // Drop expired reminders past the start+60s grace window
    if (nowEpoch >= rem.startEpoch + 60u) {
      continue;
    }

    if (HasFired(rem.startEpoch, rem.titleHash)) {
      continue;
    }

    if (nowEpoch >= rem.triggerEpoch) {
      RecordFired(rem.startEpoch, rem.titleHash);

      uint8_t evH = 0;
      uint8_t evM = 0;
      EpochToLocalHM(rem.startEpoch, evH, evM);
      char hmBuf[12];
      FormatTime(evH, evM, h12, hmBuf, sizeof(hmBuf));

      char titleBuf[32];
      if (nowEpoch >= rem.startEpoch) {
        std::snprintf(titleBuf, sizeof(titleBuf), "Now %s", hmBuf);
      } else {
        const unsigned minsLeft = static_cast<unsigned>((rem.startEpoch - nowEpoch + 59u) / 60u);
        std::snprintf(titleBuf, sizeof(titleBuf), "In %um %s", minsLeft, hmBuf);
      }

      char bodyBuf[64];
      const char* safeTitle = (rem.title[0] != '\0') ? rem.title : "Event";
      if (rem.location[0] != '\0') {
        std::snprintf(bodyBuf, sizeof(bodyBuf), "%.35s\n%.19s", safeTitle, rem.location);
      } else {
        std::snprintf(bodyBuf, sizeof(bodyBuf), "%.35s", safeTitle);
      }

      // Pack InfiniTime's exact "Title\0Message\0" layout
      char payload[NotificationManager::MessageSize];
      const size_t tLen = std::min<size_t>(std::strlen(titleBuf), 28u);
      std::memcpy(payload, titleBuf, tLen);
      payload[tLen] = '\0';
      const size_t maxBody = (NotificationManager::MessageSize - 2u) - tLen;
      const size_t bLen = std::min<size_t>(std::strlen(bodyBuf), maxBody);
      std::memcpy(payload + tLen + 1u, bodyBuf, bLen);
      const auto totalSize = static_cast<uint8_t>(tLen + 1u + bLen + 1u);

      NotificationManager::Notification notif(payload, totalSize);
      notif.category = NotificationManager::Categories::Schedule;
      notificationManager.Push(std::move(notif));
      firedAny = true;
      continue;
    }

    if (writeOut != i) {
      cached[writeOut] = rem;
    }
    ++writeOut;
  }

  cachedCount = writeOut;
  return firedAny;
}
