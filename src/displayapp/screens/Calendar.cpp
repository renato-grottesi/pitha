#include "displayapp/screens/Calendar.h"
#include "displayapp/screens/BentoUi.h"
#include "displayapp/screens/GameMenu.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

using namespace Pinetime::Applications::Screens;
using CalCtrl = Pinetime::Controllers::CalendarController;
using CalEvent = Pinetime::Controllers::CalendarController::CalEvent;

static_assert(sizeof(Calendar) <= 576, "Calendar must stay lean on FreeRTOS heap");

namespace {
  using GameMenu::DrawFilledRect;
  using GameMenu::DrawTextCenter;
  using GameMenu::PointInArea;

  constexpr lv_area_t kAreaPrevBtn = {4, 3, 32, 29};
  constexpr lv_area_t kAreaTitleTap = {33, 3, 207, 29};
  constexpr lv_area_t kAreaNextBtn = {208, 3, 235, 29};

  constexpr lv_area_t kAreaTabDay = {4, 212, 77, 236};
  constexpr lv_area_t kAreaTabWeek = {83, 212, 156, 236};
  constexpr lv_area_t kAreaTabMonth = {162, 212, 235, 236};

  constexpr lv_area_t kAreaDetailBack = {4, 3, 188, 29};
  constexpr lv_area_t kAreaPeekCard = {4, 142, 235, 204};

  constexpr lv_coord_t kDayCardY0 = 34;
  constexpr lv_coord_t kDayCardH = 55;
  constexpr lv_coord_t kDayCardGap = 5;

  constexpr lv_coord_t kWeekY0 = 33;
  constexpr lv_coord_t kWeekPitch = 24;

  constexpr lv_coord_t kMonthX0 = 4;
  constexpr lv_coord_t kMonthY0 = 48;
  constexpr lv_coord_t kMonthColW = 33;
  constexpr lv_coord_t kMonthRowH = 26;

  constexpr uint32_t kDefaultFallbackDay = 20454u; // 2026-01-01 if clock unsynced

  lv_area_t DayCardArea(uint8_t slot) {
    const lv_coord_t y1 = static_cast<lv_coord_t>(kDayCardY0 + slot * (kDayCardH + kDayCardGap));
    return {4, y1, 235, static_cast<lv_coord_t>(y1 + kDayCardH - 1)};
  }

  lv_coord_t MeasureText(const char* txt, const lv_font_t* font) {
    if (txt == nullptr || txt[0] == '\0') {
      return 0;
    }
    return _lv_txt_get_width(txt, static_cast<uint32_t>(std::strlen(txt)), font, 0, LV_TXT_FLAG_NONE);
  }

  void DrawTextLeft(lv_coord_t x,
                    lv_coord_t y1,
                    lv_coord_t y2,
                    const lv_area_t* clipArea,
                    const lv_font_t* font,
                    lv_color_t color,
                    const char* txt) {
    if (txt == nullptr || txt[0] == '\0') {
      return;
    }
    const lv_coord_t h = lv_font_get_line_height(font);
    const lv_coord_t y = static_cast<lv_coord_t>(y1 + (y2 - y1 + 1 - h) / 2);
    lv_draw_label_dsc_t dsc;
    lv_draw_label_dsc_init(&dsc);
    dsc.font = font;
    dsc.color = color;
    dsc.opa = LV_OPA_COVER;
    dsc.flag = LV_TXT_FLAG_EXPAND;
    const lv_area_t coords = {x, y, 239, 239};
    lv_draw_label(&coords, clipArea, &dsc, txt, nullptr);
  }

  void DrawTextRight(lv_coord_t rx,
                     lv_coord_t y1,
                     lv_coord_t y2,
                     const lv_area_t* clipArea,
                     const lv_font_t* font,
                     lv_color_t color,
                     const char* txt) {
    const lv_coord_t w = MeasureText(txt, font);
    DrawTextLeft(static_cast<lv_coord_t>(rx - w), y1, y2, clipArea, font, color, txt);
  }

  void DrawPillBox(const lv_area_t& box,
                   const lv_area_t* clipArea,
                   lv_color_t bg,
                   lv_color_t border,
                   lv_coord_t radius,
                   lv_color_t textCol,
                   const char* txt) {
    DrawFilledRect(box, clipArea, bg, radius, 1, border);
    DrawTextCenter(box, clipArea, &jetbrains_mono_14, textCol, txt);
  }

  void FormatDowDayMon(uint32_t epochDay, const char* prefix, char* out, size_t cap) {
    uint16_t y = 0;
    uint8_t m = 0, d = 0;
    CalCtrl::CivilFromDays(epochDay, y, m, d);
    std::snprintf(out,
                  cap,
                  "%s%s %u %s",
                  prefix,
                  CalCtrl::DowShort3Upper(CalCtrl::DayOfWeekMon0(epochDay)),
                  static_cast<unsigned>(d),
                  CalCtrl::MonthShortUpper(m));
  }

  void CopyTruncated(char* dst, size_t dstCap, const char* src, size_t maxChars) {
    if (dst == nullptr || dstCap == 0) {
      return;
    }
    if (src == nullptr) {
      dst[0] = '\0';
      return;
    }
    const size_t cap = std::min(dstCap - 1u, maxChars);
    const size_t len = std::strlen(src);
    if (len <= cap) {
      std::memcpy(dst, src, len);
      dst[len] = '\0';
      return;
    }
    if (cap >= 3u) {
      std::memcpy(dst, src, cap - 2u);
      dst[cap - 2u] = '.';
      dst[cap - 1u] = '.';
      dst[cap] = '\0';
    } else {
      std::memcpy(dst, src, cap);
      dst[cap] = '\0';
    }
  }

  void WrapTwoLines(const char* src, size_t maxPerLine, char* line1, size_t cap1, char* line2, size_t cap2) {
    line1[0] = '\0';
    line2[0] = '\0';
    if (src == nullptr || src[0] == '\0') {
      std::snprintf(line1, cap1, "Event");
      return;
    }
    while (*src == ' ') {
      ++src;
    }
    const size_t len = std::strlen(src);
    const size_t limit1 = std::min(maxPerLine, cap1 - 1u);
    if (len <= limit1) {
      std::memcpy(line1, src, len);
      line1[len] = '\0';
      return;
    }

    size_t split = limit1;
    for (size_t i = limit1; i > 0; --i) {
      if (src[i] == ' ') {
        split = i;
        break;
      }
    }
    std::memcpy(line1, src, split);
    line1[split] = '\0';

    const char* rest = src + split;
    while (*rest == ' ') {
      ++rest;
    }
    CopyTruncated(line2, cap2, rest, maxPerLine);
  }

  lv_design_res_t DesignCallback(lv_obj_t* obj, const lv_area_t* clipArea, lv_design_mode_t mode) {
    auto* screen = static_cast<Calendar*>(obj->user_data);
    if (screen == nullptr) {
      return LV_DESIGN_RES_OK;
    }
    return screen->OnDesign(clipArea, mode);
  }

  void EventCallback(lv_obj_t* obj, lv_event_t event) {
    auto* screen = static_cast<Calendar*>(obj->user_data);
    if (screen != nullptr) {
      screen->OnEvent(obj, event);
    }
  }
}

Calendar::Calendar(Controllers::CalendarController* calendarController,
                   Controllers::DateTime& dateTimeController,
                   Controllers::Settings& settingsController,
                   Controllers::MotorController& motorController)
  : calendarController {calendarController},
    dateTimeController {dateTimeController},
    settingsController {settingsController},
    motorController {motorController} {

  todayEpochDay = CurrentTodayEpochDay();
  selectedEpochDay = todayEpochDay;
  nowEpochCached = CurrentNowEpoch();
  lastSeenMinute = dateTimeController.Minutes();
  if (calendarController != nullptr) {
    lastSeenVersion = calendarController->GetVersion();
  }

  ReloadActiveView();

  canvasObj = lv_obj_create(lv_scr_act(), nullptr);
  lv_obj_set_pos(canvasObj, 0, 0);
  lv_obj_set_size(canvasObj, 240, 240);
  lv_obj_set_click(canvasObj, true);
  canvasObj->user_data = this;
  lv_obj_set_design_cb(canvasObj, DesignCallback);
  lv_obj_set_event_cb(canvasObj, EventCallback);
  lv_obj_invalidate(canvasObj);

  taskRefresh = lv_task_create(RefreshTaskCallback, 500, LV_TASK_PRIO_MID, this);
}

Calendar::~Calendar() {
  lv_task_del(taskRefresh);
  lv_obj_clean(lv_scr_act());
}

void Calendar::PlayHaptic(uint8_t ms) {
  motorController.RunUiHaptic(ms);
}

bool Calendar::Is12Hour() const {
  return settingsController.GetClockType() == Controllers::Settings::ClockType::H12;
}

uint32_t Calendar::CurrentTodayEpochDay() const {
  const uint16_t y = dateTimeController.Year();
  if (y < 2024) {
    return kDefaultFallbackDay;
  }
  const uint32_t d = CalCtrl::DaysFromCivil(y, static_cast<int32_t>(dateTimeController.Month()), dateTimeController.Day());
  return (d > 0) ? d : kDefaultFallbackDay;
}

uint32_t Calendar::CurrentNowEpoch() const {
  const uint16_t y = dateTimeController.Year();
  if (y < 2024) {
    return kDefaultFallbackDay * 86400u;
  }
  const auto tp = dateTimeController.CurrentDateTime();
  const auto secs = std::chrono::duration_cast<std::chrono::seconds>(tp.time_since_epoch()).count();
  if (secs > 0) {
    return static_cast<uint32_t>(secs);
  }
  return CurrentTodayEpochDay() * 86400u + static_cast<uint32_t>(dateTimeController.Hours()) * 3600u +
         static_cast<uint32_t>(dateTimeController.Minutes()) * 60u + static_cast<uint32_t>(dateTimeController.Seconds());
}

void Calendar::Refresh() {
  bool dirty = false;
  const uint8_t curMin = dateTimeController.Minutes();
  if (curMin != lastSeenMinute) {
    lastSeenMinute = curMin;
    todayEpochDay = CurrentTodayEpochDay();
    nowEpochCached = CurrentNowEpoch();
    dirty = true;
  }
  if (calendarController != nullptr && !calendarController->IsTransferInProgress()) {
    const uint32_t ver = calendarController->GetVersion();
    if (ver != lastSeenVersion) {
      lastSeenVersion = ver;
      todayEpochDay = CurrentTodayEpochDay();
      nowEpochCached = CurrentNowEpoch();
      ReloadActiveView();
      dirty = true;
    }
  }
  if (dirty && canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

void Calendar::JumpToToday() {
  todayEpochDay = CurrentTodayEpochDay();
  nowEpochCached = CurrentNowEpoch();
  selectedEpochDay = todayEpochDay;
  dayPage = 0;
  ReloadActiveView();
  if (canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

void Calendar::StepDate(int32_t delta) {
  if (currentView == View::Day || currentView == View::Week) {
    const int32_t step = (currentView == View::Week) ? (delta * 7) : delta;
    const int32_t next = static_cast<int32_t>(selectedEpochDay) + step;
    if (next >= 19723 && next <= 47482) { // 2024..2100
      selectedEpochDay = static_cast<uint32_t>(next);
      if (currentView == View::Day) {
        dayPage = 0;
        LoadDayView();
      } else {
        LoadWeekView();
      }
    }
  } else if (currentView == View::Month) {
    uint16_t y = 0;
    uint8_t m = 0;
    uint8_t d = 0;
    CalCtrl::CivilFromDays(selectedEpochDay, y, m, d);
    int32_t ym = static_cast<int32_t>(y) * 12 + (static_cast<int32_t>(m) - 1) + delta;
    if (ym >= 2024 * 12 && ym <= 2100 * 12 + 11) {
      const auto ny = static_cast<uint16_t>(ym / 12);
      const auto nm = static_cast<uint8_t>((ym % 12) + 1);
      const uint8_t maxD = CalCtrl::DaysInMonth(ny, nm);
      selectedEpochDay = CalCtrl::DaysFromCivil(ny, nm, std::min(d, maxD));
      LoadMonthView();
    }
  }
  if (canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

void Calendar::SetView(View nextView) {
  currentView = nextView;
  if (nextView == View::Day) {
    dayPage = 0;
  }
  if (nextView != View::Detail) {
    ReloadActiveView();
  }
  if (canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

void Calendar::ReloadActiveView() {
  hasCalendarData = (calendarController != nullptr && calendarController->IsValid() && calendarController->EventCount() > 0);
  switch (currentView) {
    case View::Day:
      LoadDayView();
      break;
    case View::Week:
      LoadWeekView();
      break;
    case View::Month:
      LoadMonthView();
      break;
    case View::Detail:
      break;
  }
}

void Calendar::LoadDayView() {
  hasCalendarData = (calendarController != nullptr && calendarController->IsValid() && calendarController->EventCount() > 0);
  visibleCardCount = 0;
  dayTotalEvents = 0;
  hasPeekEvent = false;
  dayHasEarlierUpcoming = false;

  if (!hasCalendarData) {
    return;
  }

  const uint32_t dayStart = selectedEpochDay * 86400u;
  const uint32_t dayEnd = dayStart + 86400u;
  const uint16_t pageStartIdx = static_cast<uint16_t>(dayPage) * 3u;
  const uint32_t nowSec = nowEpochCached;

  struct DayLoadCtx {
    Calendar* self;
    uint32_t dayStart;
    uint32_t dayEnd;
    uint32_t nowSec;
    uint16_t pageStartIdx;
  } ctx {this, dayStart, dayEnd, nowSec, pageStartIdx};

  calendarController->ScanEvents(
    dayEnd,
    +[](uint16_t /*idx*/, const CalEvent& ev, void* raw) -> bool {
      auto* c = static_cast<DayLoadCtx*>(raw);
      if (!CalCtrl::EventOverlapsWindow(ev, c->dayStart, c->dayEnd)) {
        return true;
      }
      const bool isTimedUpcoming = ((ev.flags & CalCtrl::kFlagAllDay) == 0) && (ev.startEpoch > c->nowSec);
      if (c->self->dayTotalEvents < c->pageStartIdx && isTimedUpcoming) {
        c->self->dayHasEarlierUpcoming = true;
      }
      if (c->self->dayTotalEvents >= c->pageStartIdx && c->self->visibleCardCount < 3u) {
        c->self->pageEvents[c->self->visibleCardCount++] = ev;
      }
      ++c->self->dayTotalEvents;
      return true;
    },
    &ctx);

  // Clamp page if event count shrank after a sync
  if (dayTotalEvents > 0 && visibleCardCount == 0 && dayPage > 0) {
    dayPage = static_cast<uint8_t>((dayTotalEvents - 1u) / 3u);
    LoadDayView();
    return;
  }

  // When selected day has 0 events, locate the next upcoming event for the peek card
  if (dayTotalEvents == 0) {
    struct PeekCtx {
      Calendar* self;
      uint32_t searchFrom;
    } pctx {this, std::max(nowSec, dayEnd)};
    calendarController->ScanEvents(
      0,
      +[](uint16_t /*idx*/, const CalEvent& ev, void* raw) -> bool {
        auto* c = static_cast<PeekCtx*>(raw);
        if (ev.startEpoch >= c->searchFrom ||
            (((ev.flags & CalCtrl::kFlagAllDay) == 0) && CalCtrl::EventEndEpoch(ev) > c->searchFrom)) {
          c->self->pageEvents[0] = ev;
          c->self->hasPeekEvent = true;
          return false;
        }
        return true;
      },
      &pctx);
  }
}

void Calendar::LoadWeekView() {
  hasCalendarData = (calendarController != nullptr && calendarController->IsValid() && calendarController->EventCount() > 0);
  for (auto& r : weekRows) {
    r = {};
  }
  if (!hasCalendarData) {
    return;
  }

  const uint32_t weekMon = selectedEpochDay - CalCtrl::DayOfWeekMon0(selectedEpochDay);
  struct WeekCtx {
    Calendar* self;
    uint32_t weekStart;
    uint32_t weekEnd;
  } ctx {this, weekMon * 86400u, (weekMon + 7u) * 86400u};

  calendarController->ScanEvents(
    ctx.weekEnd,
    +[](uint16_t /*idx*/, const CalEvent& ev, void* raw) -> bool {
      auto* c = static_cast<WeekCtx*>(raw);
      if (!CalCtrl::EventOverlapsWindow(ev, c->weekStart, c->weekEnd)) {
        return true;
      }
      for (uint8_t d = 0; d < 7; ++d) {
        const uint32_t ds = c->weekStart + static_cast<uint32_t>(d) * 86400u;
        if (CalCtrl::EventOverlapsWindow(ev, ds, ds + 86400u)) {
          WeekRowInfo& row = c->self->weekRows[d];
          if (row.count == 0) {
            row.firstAllDay = ((ev.flags & CalCtrl::kFlagAllDay) != 0);
            CalCtrl::EpochToLocalHM(ev.startEpoch, row.firstHour, row.firstMin);
            CopyTruncated(row.firstTitle, sizeof(row.firstTitle), ev.title, 14);
          }
          if (row.count < 99) {
            ++row.count;
          }
        }
      }
      return true;
    },
    &ctx);
}

void Calendar::LoadMonthView() {
  hasCalendarData = (calendarController != nullptr && calendarController->IsValid() && calendarController->EventCount() > 0);
  uint8_t selDay = 1;
  CalCtrl::CivilFromDays(selectedEpochDay, monthYear, monthNum, selDay);
  monthDays = CalCtrl::DaysInMonth(monthYear, monthNum);
  const uint32_t firstEpochDay = CalCtrl::DaysFromCivil(monthYear, monthNum, 1);
  monthFirstDow = CalCtrl::DayOfWeekMon0(firstEpochDay);
  monthTimedMask = 0;
  monthAllDayMask = 0;

  if (!hasCalendarData) {
    return;
  }

  struct MonthCtx {
    Calendar* self;
    uint32_t monthStart;
    uint32_t monthEnd;
  } ctx {this, firstEpochDay * 86400u, (firstEpochDay + monthDays) * 86400u};

  calendarController->ScanEvents(
    ctx.monthEnd,
    +[](uint16_t /*idx*/, const CalEvent& ev, void* raw) -> bool {
      auto* c = static_cast<MonthCtx*>(raw);
      if (!CalCtrl::EventOverlapsWindow(ev, c->monthStart, c->monthEnd)) {
        return true;
      }
      const bool allDay = ((ev.flags & CalCtrl::kFlagAllDay) != 0);
      const uint32_t firstOverlapDay = (ev.startEpoch > c->monthStart) ? ((ev.startEpoch - c->monthStart) / 86400u) : 0u;
      uint32_t lastOverlapDay = firstOverlapDay;
      if (ev.durationMin > 0) {
        const uint32_t evEnd = ev.startEpoch + static_cast<uint32_t>(ev.durationMin) * 60u;
        if (evEnd > c->monthStart + 1u) {
          lastOverlapDay = std::min<uint32_t>(c->self->monthDays - 1u, (evEnd - 1u - c->monthStart) / 86400u);
        }
      }
      for (uint32_t d = firstOverlapDay; d <= lastOverlapDay && d < c->self->monthDays; ++d) {
        if (allDay) {
          c->self->monthAllDayMask |= (1u << d);
        } else {
          c->self->monthTimedMask |= (1u << d);
        }
      }
      return true;
    },
    &ctx);
}

void Calendar::OpenEventDetail(uint8_t cardSlot) {
  if (cardSlot >= visibleCardCount) {
    return;
  }
  detailEvent = pageEvents[cardSlot];
  detailDayIdx = static_cast<uint16_t>(static_cast<uint16_t>(dayPage) * 3u + cardSlot);
  currentView = View::Detail;
  if (canvasObj != nullptr) {
    lv_obj_invalidate(canvasObj);
  }
}

void Calendar::OpenDetailByDayIndex(uint16_t targetDayIdx) {
  if (!hasCalendarData || targetDayIdx >= dayTotalEvents) {
    return;
  }
  struct FindCtx {
    Calendar* self;
    uint32_t dayStart;
    uint32_t dayEnd;
    uint16_t targetIdx;
    uint16_t matchIdx;
    bool found;
  } ctx {this, selectedEpochDay * 86400u, (selectedEpochDay + 1u) * 86400u, targetDayIdx, 0, false};

  calendarController->ScanEvents(
    ctx.dayEnd,
    +[](uint16_t /*idx*/, const CalEvent& ev, void* raw) -> bool {
      auto* c = static_cast<FindCtx*>(raw);
      if (!CalCtrl::EventOverlapsWindow(ev, c->dayStart, c->dayEnd)) {
        return true;
      }
      if (c->matchIdx == c->targetIdx) {
        c->self->detailEvent = ev;
        c->found = true;
        return false;
      }
      ++c->matchIdx;
      return true;
    },
    &ctx);

  if (ctx.found) {
    detailDayIdx = targetDayIdx;
    dayPage = static_cast<uint8_t>(targetDayIdx / 3u);
    currentView = View::Detail;
    if (canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
  }
}

bool Calendar::OnTouchEvent(TouchEvents event) {
  if (currentView == View::Detail) {
    if (event == TouchEvents::SwipeRight) {
      swipeCancelledTap = true;
      PlayHaptic(10);
      LoadDayView();
      currentView = View::Day;
      if (canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
      return true;
    }
    if (event == TouchEvents::SwipeUp && detailDayIdx + 1u < dayTotalEvents) {
      swipeCancelledTap = true;
      PlayHaptic(10);
      OpenDetailByDayIndex(static_cast<uint16_t>(detailDayIdx + 1u));
      return true;
    }
    if (event == TouchEvents::SwipeDown && detailDayIdx > 0) {
      swipeCancelledTap = true;
      PlayHaptic(10);
      OpenDetailByDayIndex(static_cast<uint16_t>(detailDayIdx - 1u));
      return true;
    }
    return true;
  }

  if (event == TouchEvents::SwipeLeft) {
    swipeCancelledTap = true;
    PlayHaptic(10);
    StepDate(+1);
    return true;
  }
  if (event == TouchEvents::SwipeRight) {
    swipeCancelledTap = true;
    PlayHaptic(10);
    StepDate(-1);
    return true;
  }
  if (currentView == View::Day) {
    if (event == TouchEvents::SwipeUp && static_cast<uint16_t>(dayPage + 1u) * 3u < dayTotalEvents) {
      swipeCancelledTap = true;
      PlayHaptic(10);
      ++dayPage;
      LoadDayView();
      if (canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
      return true;
    }
    if (event == TouchEvents::SwipeDown && dayPage > 0) {
      swipeCancelledTap = true;
      PlayHaptic(10);
      --dayPage;
      LoadDayView();
      if (canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
      return true;
    }
  }
  return false;
}

bool Calendar::OnButtonPushed() {
  if (currentView == View::Detail) {
    PlayHaptic(10);
    LoadDayView();
    currentView = View::Day;
    if (canvasObj != nullptr) {
      lv_obj_invalidate(canvasObj);
    }
    return true;
  }
  return false;
}

void Calendar::OnEvent(lv_obj_t*, lv_event_t event) {
  if (event == LV_EVENT_PRESSED) {
    swipeCancelledTap = false;
    return;
  }
  if (event != LV_EVENT_CLICKED || swipeCancelledTap) {
    return;
  }
  lv_indev_t* indev = lv_indev_get_act();
  if (indev == nullptr) {
    return;
  }
  lv_point_t pt {};
  lv_indev_get_point(indev, &pt);
  HandleTap(pt.x, pt.y);
}

void Calendar::HandleTap(lv_coord_t x, lv_coord_t y) {
  if (currentView == View::Detail) {
    if (PointInArea(kAreaDetailBack, x, y)) {
      PlayHaptic(12);
      LoadDayView();
      currentView = View::Day;
      if (canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
    }
    return;
  }

  // Top header navigation
  if (PointInArea(kAreaPrevBtn, x, y)) {
    PlayHaptic(12);
    StepDate(-1);
    return;
  }
  if (PointInArea(kAreaNextBtn, x, y)) {
    PlayHaptic(12);
    StepDate(+1);
    return;
  }
  if (PointInArea(kAreaTitleTap, x, y)) {
    PlayHaptic(14);
    JumpToToday();
    return;
  }

  // Bottom 3-pill view switcher
  if (PointInArea(kAreaTabDay, x, y)) {
    if (currentView != View::Day) {
      PlayHaptic(12);
      SetView(View::Day);
    }
    return;
  }
  if (PointInArea(kAreaTabWeek, x, y)) {
    if (currentView != View::Week) {
      PlayHaptic(12);
      SetView(View::Week);
    }
    return;
  }
  if (PointInArea(kAreaTabMonth, x, y)) {
    if (currentView != View::Month) {
      PlayHaptic(12);
      SetView(View::Month);
    }
    return;
  }

  // Body interactions per view
  if (currentView == View::Day) {
    if (dayTotalEvents > 0) {
      for (uint8_t i = 0; i < visibleCardCount; ++i) {
        if (PointInArea(DayCardArea(i), x, y)) {
          PlayHaptic(12);
          OpenEventDetail(i);
          return;
        }
      }
    } else if (hasCalendarData && hasPeekEvent && PointInArea(kAreaPeekCard, x, y)) {
      PlayHaptic(14);
      const CalEvent target = pageEvents[0];
      selectedEpochDay = target.startEpoch / 86400u;
      dayPage = 0;
      LoadDayView();
      // Open detail directly on the peeked event (or stay on Day View if first card)
      for (uint8_t i = 0; i < visibleCardCount; ++i) {
        if (pageEvents[i].startEpoch == target.startEpoch &&
            std::strncmp(pageEvents[i].title, target.title, sizeof(target.title)) == 0) {
          OpenEventDetail(i);
          return;
        }
      }
      if (canvasObj != nullptr) {
        lv_obj_invalidate(canvasObj);
      }
      return;
    }
  } else if (currentView == View::Week) {
    if (x >= 4 && x <= 235 && y >= kWeekY0 && y < kWeekY0 + 7 * kWeekPitch) {
      const auto row = static_cast<uint8_t>((y - kWeekY0) / kWeekPitch);
      if (row < 7) {
        PlayHaptic(12);
        const uint32_t weekMon = selectedEpochDay - CalCtrl::DayOfWeekMon0(selectedEpochDay);
        selectedEpochDay = weekMon + row;
        SetView(View::Day);
      }
    }
  } else if (currentView == View::Month) {
    if (x >= kMonthX0 && x < kMonthX0 + 7 * kMonthColW && y >= kMonthY0 && y < kMonthY0 + 6 * kMonthRowH) {
      const auto col = static_cast<uint8_t>((x - kMonthX0) / kMonthColW);
      const auto row = static_cast<uint8_t>((y - kMonthY0) / kMonthRowH);
      const int cellIdx = static_cast<int>(row) * 7 + static_cast<int>(col);
      const int dayNum = cellIdx - static_cast<int>(monthFirstDow) + 1;
      if (dayNum >= 1 && dayNum <= static_cast<int>(monthDays)) {
        PlayHaptic(12);
        selectedEpochDay = CalCtrl::DaysFromCivil(monthYear, monthNum, dayNum);
        SetView(View::Day);
      }
    }
  }
}

lv_design_res_t Calendar::OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode) {
  if (mode != LV_DESIGN_DRAW_MAIN) {
    return LV_DESIGN_RES_OK;
  }

  DrawFilledRect({0, 0, 239, 239}, clipArea, BentoUi::kScreenBg, 0);

  if (currentView == View::Detail) {
    DrawDetailView(clipArea);
    return LV_DESIGN_RES_OK;
  }

  DrawHeader(clipArea);

  switch (currentView) {
    case View::Day:
      DrawDayView(clipArea);
      break;
    case View::Week:
      DrawWeekView(clipArea);
      break;
    case View::Month:
      DrawMonthView(clipArea);
      break;
    case View::Detail:
      break;
  }

  DrawBottomTabs(clipArea);
  return LV_DESIGN_RES_OK;
}

void Calendar::DrawHeader(const lv_area_t* clipArea) {
  DrawPillBox(kAreaPrevBtn, clipArea, BentoUi::kSurface, BentoUi::kBorder, 8, LV_COLOR_WHITE, "<");
  DrawPillBox(kAreaNextBtn, clipArea, BentoUi::kSurface, BentoUi::kBorder, 8, LV_COLOR_WHITE, ">");

  char titleBuf[28];
  if (currentView == View::Day) {
    FormatDowDayMon(selectedEpochDay, "", titleBuf, sizeof(titleBuf));
    if (selectedEpochDay == todayEpochDay) {
      DrawTextLeft(38, 3, 29, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, titleBuf);
      DrawPillBox({148, 5, 205, 27}, clipArea, BentoUi::kCyanBg, BentoUi::kCyan, 7, BentoUi::kCyan, "TODAY");
    } else {
      DrawTextCenter(kAreaTitleTap, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, titleBuf);
    }
  } else if (currentView == View::Week) {
    const uint32_t weekMon = selectedEpochDay - CalCtrl::DayOfWeekMon0(selectedEpochDay);
    uint16_t y1 = 0, y2 = 0;
    uint8_t m1 = 0, m2 = 0, d1 = 0, d2 = 0;
    CalCtrl::CivilFromDays(weekMon, y1, m1, d1);
    CalCtrl::CivilFromDays(weekMon + 6u, y2, m2, d2);
    std::snprintf(titleBuf,
                  sizeof(titleBuf),
                  "%02u - %02u %s",
                  static_cast<unsigned>(d1),
                  static_cast<unsigned>(d2),
                  CalCtrl::MonthShortUpper(m2));
    DrawTextLeft(38, 3, 29, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, titleBuf);

    char wkBuf[8];
    std::snprintf(wkBuf, sizeof(wkBuf), "W%02u", static_cast<unsigned>(CalCtrl::IsoWeekNumber(weekMon)));
    DrawPillBox({166, 5, 204, 27}, clipArea, BentoUi::kIndigoBg, BentoUi::kIndigo, 7, BentoUi::kIndigo, wkBuf);
  } else if (currentView == View::Month) {
    std::snprintf(titleBuf, sizeof(titleBuf), "%s %u", CalCtrl::MonthShortUpper(monthNum), static_cast<unsigned>(monthYear));
    DrawTextCenter(kAreaTitleTap, clipArea, &jetbrains_mono_bold_20, LV_COLOR_WHITE, titleBuf);
  }
}

void Calendar::DrawBottomTabs(const lv_area_t* clipArea) {
  auto drawTab = [&](const lv_area_t& box, const char* label, bool active) {
    DrawPillBox(box,
                clipArea,
                active ? BentoUi::kCyanBg : BentoUi::kSurface,
                active ? BentoUi::kCyan : BentoUi::kBorder,
                8,
                active ? BentoUi::kCyan : BentoUi::kMuted,
                label);
  };
  drawTab(kAreaTabDay, "DAY", currentView == View::Day);
  drawTab(kAreaTabWeek, "WEEK", currentView == View::Week);
  drawTab(kAreaTabMonth, "MONTH", currentView == View::Month);
}

void Calendar::DrawDayView(const lv_area_t* clipArea) {
  if (!hasCalendarData) {
    const lv_area_t emptyCard = {4, 38, 235, 204};
    DrawFilledRect(emptyCard, clipArea, BentoUi::kSurface, 12, 1, BentoUi::kBorder);
    DrawTextCenter({8, 86, 231, 114}, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, "No calendar synced");
    DrawTextCenter({8, 118, 231, 142}, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "Connect Home Assistant");
    return;
  }

  const bool h12 = Is12Hour();

  if (dayTotalEvents == 0) {
    const lv_area_t freeCard = {4, 38, 235, 134};
    DrawFilledRect(freeCard, clipArea, BentoUi::kSurface, 12, 1, BentoUi::kBorder);
    DrawTextCenter({8, 60, 231, 88}, clipArea, &jetbrains_mono_bold_20, LV_COLOR_WHITE, "No events");
    DrawTextCenter({8, 92, 231, 114}, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "Free day");

    if (hasPeekEvent) {
      const CalEvent& pk = pageEvents[0];
      DrawFilledRect(kAreaPeekCard, clipArea, BentoUi::kCyanBg, 10, 1, BentoUi::kCyan);
      char hdrLine[36];
      FormatDowDayMon(pk.startEpoch / 86400u, "NEXT EVENT - ", hdrLine, sizeof(hdrLine));
      DrawTextLeft(12, 148, 168, clipArea, &jetbrains_mono_14, BentoUi::kCyan, hdrLine);

      char subLine[40];
      char shortTitle[20];
      if ((pk.flags & CalCtrl::kFlagAllDay) != 0) {
        CopyTruncated(shortTitle, sizeof(shortTitle), pk.title, 16);
        std::snprintf(subLine, sizeof(subLine), "ALL DAY %s", shortTitle);
      } else {
        uint8_t hh = 0, mm = 0;
        CalCtrl::EpochToLocalHM(pk.startEpoch, hh, mm);
        char hm[12];
        CalCtrl::FormatTime(hh, mm, h12, hm, sizeof(hm));
        CopyTruncated(shortTitle, sizeof(shortTitle), pk.title, 17);
        std::snprintf(subLine, sizeof(subLine), "%s %s", hm, shortTitle);
      }
      DrawTextLeft(12, 174, 196, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, subLine);
    } else {
      DrawFilledRect(kAreaPeekCard, clipArea, BentoUi::kSurface, 10, 1, BentoUi::kBorder);
      DrawTextCenter(kAreaPeekCard, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "No upcoming events");
    }
    return;
  }

  const uint32_t nowSec = nowEpochCached;
  bool nextUpcomingClaimed = dayHasEarlierUpcoming;

  for (uint8_t i = 0; i < visibleCardCount; ++i) {
    const CalEvent& ev = pageEvents[i];
    const lv_area_t card = DayCardArea(i);
    const bool allDay = ((ev.flags & CalCtrl::kFlagAllDay) != 0);
    const uint32_t evEnd = CalCtrl::EventEndEpoch(ev);

    lv_color_t cardBg = BentoUi::kSurface;
    lv_color_t cardBorder = BentoUi::kBorder;
    lv_color_t accentCol = BentoUi::kCyan;
    lv_color_t topCol = BentoUi::kCyan;
    lv_color_t titleCol = LV_COLOR_WHITE;
    char badgeBuf[12] = "";
    lv_color_t badgeBg = BentoUi::kSurface2;
    lv_color_t badgeCol = BentoUi::kCyan;

    char topBuf[28];
    if (allDay) {
      accentCol = BentoUi::kAmber;
      topCol = BentoUi::kAmber;
      std::snprintf(topBuf, sizeof(topBuf), "ALL DAY");
    } else {
      uint8_t sh = 0, sm = 0, eh = 0, em = 0;
      CalCtrl::EpochToLocalHM(ev.startEpoch, sh, sm);
      CalCtrl::EpochToLocalHM(evEnd, eh, em);
      char sBuf[12], eBuf[12];
      CalCtrl::FormatTime(sh, sm, h12, sBuf, sizeof(sBuf));
      CalCtrl::FormatTime(eh, em, h12, eBuf, sizeof(eBuf));
      std::snprintf(topBuf, sizeof(topBuf), "%s-%s", sBuf, eBuf);

      if (nowSec >= evEnd) {
        accentCol = BentoUi::kDotOff;
        topCol = BentoUi::kDotOff;
        titleCol = BentoUi::kMuted;
      } else if (nowSec >= ev.startEpoch) {
        cardBg = BentoUi::kGreenBg;
        cardBorder = BentoUi::kGreen;
        accentCol = BentoUi::kGreen;
        topCol = BentoUi::kGreen;
        std::snprintf(badgeBuf, sizeof(badgeBuf), "NOW");
        badgeBg = BentoUi::kSurface;
        badgeCol = BentoUi::kGreen;
      } else if (!nextUpcomingClaimed) {
        nextUpcomingClaimed = true;
        cardBg = BentoUi::kCyanBg;
        cardBorder = BentoUi::kCyan;
        accentCol = BentoUi::kCyan;
        topCol = BentoUi::kCyan;
        badgeBg = BentoUi::kSurface;
        badgeCol = BentoUi::kCyan;
        const uint32_t diffMin = std::max<uint32_t>(1u, (ev.startEpoch - nowSec + 30u) / 60u);
        if (diffMin < 60u) {
          std::snprintf(badgeBuf, sizeof(badgeBuf), "IN %uM", static_cast<unsigned>(diffMin));
        } else if (diffMin < 1440u) {
          std::snprintf(badgeBuf, sizeof(badgeBuf), "IN %uH", static_cast<unsigned>(diffMin / 60u));
        } else {
          std::snprintf(badgeBuf, sizeof(badgeBuf), "IN %uD", static_cast<unsigned>(diffMin / 1440u));
        }
      }
    }

    DrawFilledRect(card, clipArea, cardBg, 10, 1, cardBorder);
    DrawFilledRect({7, static_cast<lv_coord_t>(card.y1 + 6), 11, static_cast<lv_coord_t>(card.y2 - 6)},
                   clipArea,
                   accentCol,
                   2);

    DrawTextLeft(17, static_cast<lv_coord_t>(card.y1 + 5), static_cast<lv_coord_t>(card.y1 + 24), clipArea, &jetbrains_mono_14, topCol, topBuf);

    if (badgeBuf[0] != '\0') {
      const lv_coord_t bw = static_cast<lv_coord_t>(MeasureText(badgeBuf, &jetbrains_mono_14) + 10);
      const lv_area_t badgeBox = {static_cast<lv_coord_t>(229 - bw),
                                  static_cast<lv_coord_t>(card.y1 + 5),
                                  229,
                                  static_cast<lv_coord_t>(card.y1 + 23)};
      DrawFilledRect(badgeBox, clipArea, badgeBg, 5, 1, badgeCol);
      DrawTextCenter(badgeBox, clipArea, &jetbrains_mono_14, badgeCol, badgeBuf);
    } else if (dayTotalEvents > 3u && i == 0) {
      char pgBuf[10];
      const unsigned totalPages = static_cast<unsigned>((dayTotalEvents + 2u) / 3u);
      std::snprintf(pgBuf, sizeof(pgBuf), "%u/%u", static_cast<unsigned>(dayPage + 1u), totalPages);
      DrawTextRight(228, static_cast<lv_coord_t>(card.y1 + 5), static_cast<lv_coord_t>(card.y1 + 24), clipArea, &jetbrains_mono_14, BentoUi::kMuted, pgBuf);
    }

    char bottomBuf[36];
    const size_t tLen = std::strlen(ev.title);
    const size_t lLen = std::strlen(ev.location);
    if (lLen > 0 && (tLen + 3u + lLen) <= 24u) {
      std::snprintf(bottomBuf, sizeof(bottomBuf), "%s - %s", ev.title, ev.location);
    } else {
      CopyTruncated(bottomBuf, sizeof(bottomBuf), (tLen > 0) ? ev.title : "Event", 24u);
    }
    DrawTextLeft(
      17, static_cast<lv_coord_t>(card.y1 + 28), static_cast<lv_coord_t>(card.y2 - 5), clipArea, &jetbrains_mono_14, titleCol, bottomBuf);
  }
}

void Calendar::DrawWeekView(const lv_area_t* clipArea) {
  const uint32_t weekMon = selectedEpochDay - CalCtrl::DayOfWeekMon0(selectedEpochDay);

  for (uint8_t r = 0; r < 7; ++r) {
    const uint32_t rowDay = weekMon + r;
    const bool isToday = (rowDay == todayEpochDay);
    const lv_coord_t y1 = static_cast<lv_coord_t>(kWeekY0 + r * kWeekPitch);
    const lv_coord_t y2 = static_cast<lv_coord_t>(y1 + 22);
    const lv_area_t box = {4, y1, 235, y2};

    const lv_color_t bg = isToday ? BentoUi::kCyanBg : ((r % 2 == 0) ? BentoUi::kSurface : BentoUi::kBarBg);
    const lv_color_t border = isToday ? BentoUi::kCyan : BentoUi::kBarBorder;
    DrawFilledRect(box, clipArea, bg, 6, 1, border);

    uint16_t ry = 0;
    uint8_t rm = 0, rd = 0;
    CalCtrl::CivilFromDays(rowDay, ry, rm, rd);
    char dayLbl[10];
    std::snprintf(dayLbl, sizeof(dayLbl), "%s %02u", CalCtrl::DowShort2Upper(r), static_cast<unsigned>(rd));
    const lv_color_t dayCol = isToday ? BentoUi::kCyan : ((r >= 5) ? BentoUi::kCoral : BentoUi::kMuted);
    DrawTextLeft(10, y1, y2, clipArea, &jetbrains_mono_14, dayCol, dayLbl);

    const WeekRowInfo& info = weekRows[r];
    if (info.count == 0) {
      DrawTextLeft(60, y1, y2, clipArea, &jetbrains_mono_14, BentoUi::kDotOff, "-");
    } else {
      const size_t maxTitleChars = (info.count > 1) ? 10u : 13u;
      char shortT[16];
      CopyTruncated(shortT, sizeof(shortT), info.firstTitle, maxTitleChars);

      char midBuf[28];
      if (info.firstAllDay) {
        DrawTextLeft(60, y1, y2, clipArea, &jetbrains_mono_14, BentoUi::kAmber, "ALL");
        DrawTextLeft(90, y1, y2, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, shortT);
      } else {
        std::snprintf(
          midBuf, sizeof(midBuf), "%02u:%02u", static_cast<unsigned>(info.firstHour % 24u), static_cast<unsigned>(info.firstMin % 60u));
        DrawTextLeft(60, y1, y2, clipArea, &jetbrains_mono_14, BentoUi::kCyan, midBuf);
        DrawTextLeft(107, y1, y2, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, shortT);
      }

      if (info.count > 1) {
        char moreBuf[8];
        std::snprintf(moreBuf, sizeof(moreBuf), "+%u", static_cast<unsigned>(info.count - 1u));
        const lv_area_t badge = {203, static_cast<lv_coord_t>(y1 + 2), 231, static_cast<lv_coord_t>(y2 - 2)};
        DrawFilledRect(badge, clipArea, BentoUi::kSurface2, 5, 1, BentoUi::kBorder);
        DrawTextCenter(badge, clipArea, &jetbrains_mono_14, BentoUi::kCyan, moreBuf);
      }
    }
  }
}

void Calendar::DrawMonthView(const lv_area_t* clipArea) {
  static constexpr const char* kDowLetters[7] = {"M", "T", "W", "T", "F", "S", "S"};
  for (uint8_t c = 0; c < 7; ++c) {
    const lv_coord_t x1 = static_cast<lv_coord_t>(kMonthX0 + c * kMonthColW);
    const lv_area_t hdrCell = {x1, 32, static_cast<lv_coord_t>(x1 + kMonthColW - 1), 46};
    DrawTextCenter(hdrCell, clipArea, &jetbrains_mono_14, (c >= 5) ? BentoUi::kCoral : BentoUi::kMuted, kDowLetters[c]);
  }

  const uint32_t firstEpochDay = CalCtrl::DaysFromCivil(monthYear, monthNum, 1);

  for (uint8_t d = 1; d <= monthDays; ++d) {
    const int idx = static_cast<int>(monthFirstDow) + (static_cast<int>(d) - 1);
    const int row = idx / 7;
    const int col = idx % 7;
    if (row >= 6) {
      break;
    }

    const uint32_t dayEpoch = firstEpochDay + (d - 1u);
    const bool isToday = (dayEpoch == todayEpochDay);
    const bool isPast = (dayEpoch < todayEpochDay);

    const lv_coord_t x1 = static_cast<lv_coord_t>(kMonthX0 + col * kMonthColW + 1);
    const lv_coord_t y1 = static_cast<lv_coord_t>(kMonthY0 + row * kMonthRowH + 1);
    const lv_area_t cell = {x1, y1, static_cast<lv_coord_t>(x1 + kMonthColW - 3), static_cast<lv_coord_t>(y1 + kMonthRowH - 3)};

    if (isToday) {
      DrawFilledRect(cell, clipArea, BentoUi::kCyanBg, 6, 1, BentoUi::kCyan);
    } else if (dayEpoch == selectedEpochDay) {
      DrawFilledRect(cell, clipArea, BentoUi::kSurface, 6, 1, BentoUi::kBorder);
    }

    char numBuf[4];
    std::snprintf(numBuf, sizeof(numBuf), "%u", static_cast<unsigned>(d));
    lv_color_t numCol = LV_COLOR_WHITE;
    if (isToday) {
      numCol = BentoUi::kCyan;
    } else if (isPast) {
      numCol = BentoUi::kDotOff;
    } else if (col >= 5) {
      numCol = BentoUi::kCoral;
    }

    const lv_area_t textBox = {cell.x1, cell.y1, cell.x2, static_cast<lv_coord_t>(cell.y2 - 4)};
    DrawTextCenter(textBox, clipArea, &jetbrains_mono_14, numCol, numBuf);

    const uint32_t bit = (1u << (d - 1u));
    const bool hasTimed = ((monthTimedMask & bit) != 0);
    const bool hasAllDay = ((monthAllDayMask & bit) != 0);
    if (hasTimed || hasAllDay) {
      const lv_coord_t cx = static_cast<lv_coord_t>((cell.x1 + cell.x2) / 2);
      const lv_area_t dot = {static_cast<lv_coord_t>(cx - 2),
                             static_cast<lv_coord_t>(cell.y2 - 4),
                             static_cast<lv_coord_t>(cx + 1),
                             static_cast<lv_coord_t>(cell.y2 - 1)};
      DrawFilledRect(dot, clipArea, hasTimed ? BentoUi::kCyan : BentoUi::kAmber, 1);
    }
  }
}

void Calendar::DrawDetailView(const lv_area_t* clipArea) {
  // Top bar: "< DOW DD MON" + "i/N"
  char backBuf[24];
  FormatDowDayMon(selectedEpochDay, "< ", backBuf, sizeof(backBuf));
  DrawFilledRect({4, 3, 150, 29}, clipArea, BentoUi::kSurface, 8, 1, BentoUi::kBorder);
  DrawTextLeft(10, 3, 29, clipArea, &jetbrains_mono_14, BentoUi::kCyan, backBuf);

  if (dayTotalEvents > 0) {
    char idxBuf[12];
    std::snprintf(idxBuf, sizeof(idxBuf), "%u/%u", static_cast<unsigned>(detailDayIdx + 1u), static_cast<unsigned>(dayTotalEvents));
    DrawTextRight(233, 3, 29, clipArea, &jetbrains_mono_14, BentoUi::kMuted, idxBuf);
  }

  const bool allDay = ((detailEvent.flags & CalCtrl::kFlagAllDay) != 0);
  const uint32_t nowSec = nowEpochCached;
  const uint32_t evEnd = CalCtrl::EventEndEpoch(detailEvent);
  const bool isPast = (!allDay && nowSec >= evEnd);
  const bool isActive = (!allDay && nowSec >= detailEvent.startEpoch && nowSec < evEnd);
  const bool isUpcoming = (!allDay && nowSec < detailEvent.startEpoch);
  const bool h12 = Is12Hour();

  const lv_color_t heroAccent =
    allDay ? BentoUi::kAmber : (isActive ? BentoUi::kGreen : (isPast ? BentoUi::kDotOff : BentoUi::kCyan));

  // Hero card (y=35..124)
  const lv_area_t heroCard = {4, 35, 235, 124};
  DrawFilledRect(heroCard, clipArea, BentoUi::kSurface, 12, 1, isPast ? BentoUi::kBorder : heroAccent);
  DrawFilledRect({8, 43, 12, 116}, clipArea, heroAccent, 2);

  char timeLine[36];
  if (allDay) {
    if (detailEvent.durationMin >= 2880u) {
      std::snprintf(timeLine, sizeof(timeLine), "ALL DAY (%ud)", static_cast<unsigned>(detailEvent.durationMin / 1440u));
    } else {
      std::snprintf(timeLine, sizeof(timeLine), "ALL DAY");
    }
  } else {
    uint8_t sh = 0, sm = 0, eh = 0, em = 0;
    CalCtrl::EpochToLocalHM(detailEvent.startEpoch, sh, sm);
    CalCtrl::EpochToLocalHM(evEnd, eh, em);
    char sBuf[12], eBuf[12];
    CalCtrl::FormatTime(sh, sm, h12, sBuf, sizeof(sBuf));
    CalCtrl::FormatTime(eh, em, h12, eBuf, sizeof(eBuf));

    const unsigned durH = static_cast<unsigned>(detailEvent.durationMin / 60u);
    const unsigned durM = static_cast<unsigned>(detailEvent.durationMin % 60u);
    char durBuf[14];
    if (durH > 0 && durM > 0) {
      std::snprintf(durBuf, sizeof(durBuf), "%uh %um", durH, durM);
    } else if (durH > 0) {
      std::snprintf(durBuf, sizeof(durBuf), "%uh", durH);
    } else {
      std::snprintf(durBuf, sizeof(durBuf), "%um", durM);
    }
    const char* sep = h12 ? "-" : " - ";
    std::snprintf(timeLine, sizeof(timeLine), "%s%s%s (%s)", sBuf, sep, eBuf, durBuf);
  }
  DrawTextLeft(18, 40, 58, clipArea, &jetbrains_mono_14, heroAccent, timeLine);

  char titleL1[22];
  char titleL2[22];
  WrapTwoLines(detailEvent.title, 17u, titleL1, sizeof(titleL1), titleL2, sizeof(titleL2));
  if (titleL2[0] != '\0') {
    DrawTextLeft(18, 63, 87, clipArea, &jetbrains_mono_bold_20, LV_COLOR_WHITE, titleL1);
    DrawTextLeft(18, 90, 114, clipArea, &jetbrains_mono_bold_20, LV_COLOR_WHITE, titleL2);
  } else {
    DrawTextLeft(18, 74, 104, clipArea, &jetbrains_mono_bold_20, LV_COLOR_WHITE, titleL1);
  }

  // Location card (y=130..174)
  const lv_area_t locCard = {4, 130, 235, 174};
  DrawFilledRect(locCard, clipArea, BentoUi::kSurface, 10, 1, BentoUi::kBorder);
  DrawTextLeft(14, 134, 150, clipArea, &jetbrains_mono_14, BentoUi::kMuted, "LOCATION");
  const bool hasLoc = (detailEvent.location[0] != '\0');
  DrawTextLeft(14, 152, 170, clipArea, &jetbrains_mono_14, hasLoc ? LV_COLOR_WHITE : BentoUi::kDotOff, hasLoc ? detailEvent.location : "None");

  // Reminder card (y=180..234)
  const lv_area_t remCard = {4, 180, 235, 234};
  const bool remEnabled =
    (detailEvent.reminderMin != CalCtrl::kReminderDisabled) && ((detailEvent.flags & (CalCtrl::kFlagAllDay | CalCtrl::kFlagNoReminder)) == 0);

  if (isUpcoming && remEnabled) {
    DrawFilledRect(remCard, clipArea, BentoUi::kGreenBg, 10, 1, BentoUi::kGreen);
    char alertHdr[28];
    std::snprintf(alertHdr, sizeof(alertHdr), "OFFLINE ALERT: -%um", static_cast<unsigned>(detailEvent.reminderMin));
    DrawTextLeft(14, 186, 204, clipArea, &jetbrains_mono_14, BentoUi::kGreen, alertHdr);

    const uint32_t leadSec = static_cast<uint32_t>(detailEvent.reminderMin) * 60u;
    const uint32_t buzzEpoch = (detailEvent.startEpoch > leadSec) ? (detailEvent.startEpoch - leadSec) : detailEvent.startEpoch;
    uint8_t bh = 0, bm = 0;
    CalCtrl::EpochToLocalHM(buzzEpoch, bh, bm);
    char buzzHm[12];
    CalCtrl::FormatTime(bh, bm, h12, buzzHm, sizeof(buzzHm));
    char buzzLine[28];
    std::snprintf(buzzLine, sizeof(buzzLine), "Buzzes at %s", buzzHm);
    DrawTextLeft(14, 208, 226, clipArea, &jetbrains_mono_14, LV_COLOR_WHITE, buzzLine);
  } else {
    DrawFilledRect(remCard, clipArea, BentoUi::kSurface, 10, 1, isActive ? BentoUi::kGreen : BentoUi::kBorder);
    DrawTextLeft(14, 186, 204, clipArea, &jetbrains_mono_14, BentoUi::kMuted, allDay || isUpcoming ? "REMINDER" : "STATUS");
    const char* statusStr = "Completed";
    lv_color_t statusCol = BentoUi::kMuted;
    if (allDay) {
      statusStr = "All-day (no buzz)";
      statusCol = BentoUi::kAmber;
    } else if (isActive) {
      statusStr = "In progress";
      statusCol = BentoUi::kGreen;
    } else if (isUpcoming) {
      statusStr = "No reminder";
      statusCol = BentoUi::kMuted;
    }
    DrawTextLeft(14, 208, 226, clipArea, &jetbrains_mono_14, statusCol, statusStr);
  }
}
