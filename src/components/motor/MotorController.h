#pragma once

#include <FreeRTOS.h>
#include <timers.h>
#include <cstdint>

namespace Pinetime {
  namespace Controllers {

    class MotorController {
    public:
      MotorController() = default;

      void Init();
      void RunForDuration(uint8_t motorDuration);
      void RunUiHaptic(uint8_t motorDuration);
      void SetUiHapticsEnabled(bool enabled);
      bool IsUiHapticsEnabled() const;
      void StartRinging();
      void StartEmergencyAlarm();
      void StopRinging();
      bool IsRinging();

    private:
      static void Ring(TimerHandle_t xTimer);
      static void StopMotor(TimerHandle_t xTimer);
      TimerHandle_t shortVib;
      TimerHandle_t longVib;
      bool uiHapticsEnabled = true;
      bool emergencyMode = false;
    };
  }
}
