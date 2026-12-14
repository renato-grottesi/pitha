#pragma once

#include <array>
#include <cstdint>

namespace Pinetime {
  namespace Controllers {

    struct HrCalPreset {
      const char* label;
      uint16_t samplePeriodMs;
      uint8_t enableReg;  // bits 6:4 = HWT wait, bit 3 = PDRIVE[1]
      uint8_t pDriverReg; // bit 6 = PDRIVE[0], bit 5 = PON (1), low nibble = 0xF
      uint8_t resReg;     // bits 7:4 = HRS res, bits 3:0 = ALS res
      uint8_t hgainReg;   // bits 4:2 = HGAIN (0x00=1x, 0x04=2x, 0x08=4x, 0x0c=8x, 0x10=64x)
    };

    static constexpr uint8_t NumHrCalPresets = 6;
    static constexpr uint8_t HrCalPresetAutoAgc = 5;

    static constexpr std::array<HrCalPreset, NumHrCalPresets> HrCalPresets {{
      {"10Hz 1x 12mA", 100, 0x50, 0x2f, 0x77, 0x00},  // Exact InfiniTime stock config
      {"25Hz 1x 20mA", 40, 0x60, 0x6f, 0x66, 0x00},   // 12.5ms wait, 14-bit, 20mA, 1x
      {"25Hz 4x 20mA", 40, 0x60, 0x6f, 0x66, 0x08},   // 12.5ms wait, 14-bit, 20mA, 4x
      {"25Hz 8x 30mA", 40, 0x68, 0x2f, 0x66, 0x0c},   // 12.5ms wait, 14-bit, 30mA, 8x
      {"25Hz 4x 40mA", 40, 0x68, 0x6f, 0x66, 0x08},   // 12.5ms wait, 14-bit, 40mA, 4x
      {"25Hz Auto AGC", 40, 0x60, 0x2f, 0x66, 0x08},  // Exact live HeartRate app pipeline (AGC starting at 4x 12.5mA)
    }};

    struct __attribute__((packed)) HrCalSample {
      uint32_t dtMs;
      uint16_t hrs;
      uint16_t als;
      int16_t ax;
      int16_t ay;
      int16_t az;
      uint8_t stockBpm;
      uint8_t flags; // bit 0: ambient wipe, bits 1..3: presetId
    };
    static_assert(sizeof(HrCalSample) == 16, "HrCalSample must be 16 bytes");

    struct __attribute__((packed)) HrCalFileHeader {
      char magic[4]; // "HRCL"
      uint16_t version;
      uint16_t headerSize;
      uint32_t unixTime;
      uint16_t durationSec;
      uint16_t samplePeriodMs;
      uint8_t presetId;
      uint8_t regEnable;
      uint8_t regPDriver;
      uint8_t regRes;
      uint8_t regHgain;
      uint8_t manualBeats;
      uint8_t stockBpmLast;
      uint8_t stockBpmAvg;
      uint32_t sampleCount;
      uint32_t droppedSamples;
      uint32_t actualDurationMs;
      uint8_t reserved[12];
    };
    static_assert(sizeof(HrCalFileHeader) == 48, "HrCalFileHeader must be 48 bytes");

  }
}
