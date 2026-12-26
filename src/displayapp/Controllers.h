#pragma once

namespace Pinetime {
  namespace Applications {
    class DisplayApp;
  }

  namespace Components {
    class LittleVgl;
  }

  namespace Controllers {
    class Battery;
    class Ble;
    class DateTime;
    class NotificationManager;
    class HeartRateController;
    class Settings;
    class MotorController;
    class MotionController;
    class StopWatchController;
    class AlarmController;
    class BrightnessController;
    class SimpleWeatherService;
    class FS;
    class Timer;
    class PomodoroController;
    class CookingTimerController;
    class BreatheController;
    class LucidController;
    class HomeAssistantService;
    class CalendarController;
    class PetController;
  }

  namespace System {
    class SystemTask;
  }

  namespace Applications {
    struct AppControllers {
      const Pinetime::Controllers::Battery& batteryController;
      const Pinetime::Controllers::Ble& bleController;
      Pinetime::Controllers::DateTime& dateTimeController;
      Pinetime::Controllers::NotificationManager& notificationManager;
      Pinetime::Controllers::HeartRateController& heartRateController;
      Pinetime::Controllers::Settings& settingsController;
      Pinetime::Controllers::MotorController& motorController;
      Pinetime::Controllers::MotionController& motionController;
      Pinetime::Controllers::StopWatchController& stopWatchController;
      Pinetime::Controllers::AlarmController& alarmController;
      Pinetime::Controllers::BrightnessController& brightnessController;
      Pinetime::Controllers::SimpleWeatherService* weatherController;
      Pinetime::Controllers::FS& filesystem;
      Pinetime::Controllers::Timer& timer;
      Pinetime::Controllers::PomodoroController& pomodoroController;
      Pinetime::Controllers::CookingTimerController& cookingTimerController;
      Pinetime::Controllers::BreatheController& breatheController;
      Pinetime::Controllers::LucidController* lucidController;
      Pinetime::System::SystemTask* systemTask;
      Pinetime::Applications::DisplayApp* displayApp;
      Pinetime::Components::LittleVgl& lvgl;
      Pinetime::Controllers::HomeAssistantService* haService;
      Pinetime::Controllers::CalendarController* calendarController;
      Pinetime::Controllers::PetController& petController;
    };
  }
}
