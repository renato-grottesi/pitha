#pragma once

#include <cstdint>
#include <lvgl/lvgl.h>
#include "components/calendar/CalendarController.h"
#include "components/datetime/DateTimeController.h"
#include "components/motor/MotorController.h"
#include "components/settings/Settings.h"
#include "displayapp/Controllers.h"
#include "displayapp/apps/Apps.h"
#include "displayapp/screens/Screen.h"
#include "displayapp/screens/Symbols.h"

namespace Pinetime {
  namespace Applications {
    namespace Screens {
      class Calendar : public Screen {
      public:
        enum class View : uint8_t {
          Day = 0,
          Week = 1,
          Month = 2,
          Detail = 3,
        };

        Calendar(Controllers::CalendarController* calendarController,
                 Controllers::DateTime& dateTimeController,
                 Controllers::Settings& settingsController,
                 Controllers::MotorController& motorController);
        ~Calendar() override;

        void Refresh() override;
        bool OnTouchEvent(TouchEvents event) override;
        bool OnButtonPushed() override;

        lv_design_res_t OnDesign(const lv_area_t* clipArea, lv_design_mode_t mode);
        void OnEvent(lv_obj_t* obj, lv_event_t event);

      private:
        struct WeekRowInfo {
          uint8_t count;
          bool firstAllDay;
          uint8_t firstHour;
          uint8_t firstMin;
          char firstTitle[15];
        };

        uint32_t CurrentNowEpoch() const;
        uint32_t CurrentTodayEpochDay() const;
        bool Is12Hour() const;

        void JumpToToday();
        void StepDate(int32_t delta);
        void SetView(View nextView);
        void OpenEventDetail(uint8_t cardSlot);
        void OpenDetailByDayIndex(uint16_t targetDayIdx);

        void ReloadActiveView();
        void LoadDayView();
        void LoadWeekView();
        void LoadMonthView();

        void DrawHeader(const lv_area_t* clipArea);
        void DrawBottomTabs(const lv_area_t* clipArea);
        void DrawDayView(const lv_area_t* clipArea);
        void DrawWeekView(const lv_area_t* clipArea);
        void DrawMonthView(const lv_area_t* clipArea);
        void DrawDetailView(const lv_area_t* clipArea);

        void HandleTap(lv_coord_t x, lv_coord_t y);
        void PlayHaptic(uint8_t ms);

        Controllers::CalendarController* calendarController = nullptr;
        Controllers::DateTime& dateTimeController;
        Controllers::Settings& settingsController;
        Controllers::MotorController& motorController;

        lv_obj_t* canvasObj = nullptr;
        lv_task_t* taskRefresh = nullptr;

        uint32_t selectedEpochDay = 0;
        uint32_t todayEpochDay = 0;
        uint32_t nowEpochCached = 0;
        uint32_t lastSeenVersion = 0;
        uint8_t lastSeenMinute = 0xFF;

        View currentView = View::Day;
        uint8_t dayPage = 0;
        uint8_t visibleCardCount = 0;
        bool swipeCancelledTap = false;
        bool hasCalendarData = false;
        bool hasPeekEvent = false;
        bool dayHasEarlierUpcoming = false;

        uint16_t dayTotalEvents = 0;
        uint16_t detailDayIdx = 0; // 0-based index within selectedEpochDay

        Controllers::CalendarController::CalEvent pageEvents[3] {};
        Controllers::CalendarController::CalEvent detailEvent {};
        WeekRowInfo weekRows[7] {};

        uint16_t monthYear = 2026;
        uint8_t monthNum = 1;
        uint8_t monthFirstDow = 0;
        uint8_t monthDays = 31;
        uint32_t monthTimedMask = 0;
        uint32_t monthAllDayMask = 0;
      };
    }

    template <>
    struct AppTraits<Apps::Calendar> {
      static constexpr Apps app = Apps::Calendar;
      static constexpr const char* icon = Screens::Symbols::list;

      static Screens::Screen* Create(AppControllers& controllers) {
        return new Screens::Calendar(controllers.calendarController,
                                     controllers.dateTimeController,
                                     controllers.settingsController,
                                     controllers.motorController);
      }

      static bool IsAvailable(Pinetime::Controllers::FS& /*filesystem*/) {
        return true;
      }
    };
  }
}
