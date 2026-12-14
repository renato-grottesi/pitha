#pragma once

#include <array>
#include "drivers/TwiMaster.h"

namespace Pinetime {
  namespace Drivers {
    class Hrs3300 {
    public:
      enum class Registers : uint8_t {
        Id = 0x00,
        Enable = 0x01,
        EnableHen = 0x80,
        C1dataM = 0x08,
        C0DataM = 0x09,
        C0DataH = 0x0a,
        PDriver = 0x0c,
        C1dataH = 0x0d,
        C1dataL = 0x0e,
        C0dataL = 0x0f,
        Res = 0x16,
        Hgain = 0x17
      };

      struct PackedHrsAls {
        uint16_t hrs;
        uint16_t als;
      };

      struct Config {
        uint8_t enableReg;
        uint8_t pDriverReg;
        uint8_t resReg;
        uint8_t hgainReg;
      };

      // Monotonic 25 Hz (HWT=12.5ms, 14-bit ADC RES=0x66) LED-first AGC ladder.
      // Empirical 16-run calibration revealed TWO independent HRS3300 ceilings:
      //   1. 14-bit ADC rail: HRS + ALS <= 16383
      //   2. Pre-PGA photodiode/TIA cliff: HRS / HGAIN saturates hard above ~3500!
      // Starting at 4x / 12.5mA places typical wrists at HRS/G ~2000 (HRS ~8000) —
      // dead center of BOTH ceilings with 38% lower LED power than 20mA.
      static constexpr uint8_t NumAgcLevels = 8;
      static constexpr uint8_t DefaultAgcLevel = 2; // 25Hz 4x 12.5mA
      static constexpr std::array<Config, NumAgcLevels> AgcLevels {{
        {0x60, 0x2f, 0x66, 0x00}, // 0: 1x  12.5mA
        {0x60, 0x2f, 0x66, 0x04}, // 1: 2x  12.5mA
        {0x60, 0x2f, 0x66, 0x08}, // 2: 4x  12.5mA (default)
        {0x60, 0x6f, 0x66, 0x08}, // 3: 4x  20mA
        {0x68, 0x2f, 0x66, 0x08}, // 4: 4x  30mA
        {0x60, 0x6f, 0x66, 0x0c}, // 5: 8x  20mA
        {0x68, 0x2f, 0x66, 0x0c}, // 6: 8x  30mA
        {0x68, 0x6f, 0x66, 0x0c}, // 7: 8x  40mA
      }};
      static constexpr std::array<uint8_t, NumAgcLevels> AgcGainMult {{1, 2, 4, 4, 4, 8, 8, 8}};

      static constexpr Config DefaultConfig() {
        return AgcLevels[DefaultAgcLevel];
      }

      Hrs3300(TwiMaster& twiMaster, uint8_t twiAddress);
      Hrs3300(const Hrs3300&) = delete;
      Hrs3300& operator=(const Hrs3300&) = delete;
      Hrs3300(Hrs3300&&) = delete;
      Hrs3300& operator=(Hrs3300&&) = delete;

      void Init();
      void Enable();
      void Disable();
      void ApplyConfig(const Config& config);
      void SetAgcLevel(uint8_t level);
      void RestoreDefaultConfig();
      Config GetConfig() const {
        return currentConfig;
      }
      PackedHrsAls ReadHrsAls();

    private:
      TwiMaster& twiMaster;
      uint8_t twiAddress;
      Config currentConfig = DefaultConfig();

      void WriteRegister(uint8_t reg, uint8_t data);
      uint8_t ReadRegister(uint8_t reg);
    };
  }
}
