#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Pinetime {
  namespace Controllers {
    class Ppg {
    public:
      Ppg();

      // Feed one 25 Hz sample (hrs, als, and BMA421 accel in raw counts where 1024 == 1g).
      // Returns 1 if sustained off-wrist / blinding ambient light is detected, 0 otherwise.
      int8_t Preprocess(uint16_t hrs, uint16_t als, int16_t ax = 0, int16_t ay = 0, int16_t az = 0);

      // Run heart-rate estimation when enough new samples have arrived (every 1.0s after initial 6.0s).
      // Returns:
      //  -2 : Not enough data yet (initial fill)
      //  -1 : Lock lost / unable to obtain HR
      //   0 : No new update this tick (keep showing current state)
      // > 0 : Estimated HR in BPM
      int HeartRate();

      // Current sub-BPM tracked heart rate when locked (0.0f when unlocked).
      float TrackedBpm() const {
        return locked ? trackedBpm : 0.0f;
      }

      // Call when HRS3300 AGC steps LED current or gain so the DC shift does not inject a filter transient.
      void NotifyGainChanged();

      void Reset(bool resetDaqBuffer);

      // 25 Hz sampling rate (40 ms period)
      static constexpr int deltaTms = 40;
      static constexpr float sampleFreq = 1000.0f / static_cast<float>(deltaTms);

      // Sliding window & FFT dimensions
      static constexpr uint16_t minWindowLen = 112; // 4.5 s initial lock
      static constexpr uint16_t windowLen = 150;    // 6.0 s steady-state window (fast lock & motion recovery)
      static constexpr uint16_t stepSamples = 25;   // 1.0 s analysis cadence
      static constexpr uint16_t fftLen = 512;
      static constexpr uint16_t halfFftLen = fftLen / 2; // 256
      static constexpr float freqResBpm = (sampleFreq / static_cast<float>(fftLen)) * 60.0f;

      // Frequency bins of interest (in 512-pt FFT @ 25 Hz: 2.9297 BPM/bin)
      // Motion low band: bin 4 (11.7 BPM) .. bin 67 (196.3 BPM)
      // Cardiac ROI:     bin 14 (41.0 BPM) .. bin 67 (196.3 BPM) -> 54 bins
      static constexpr uint16_t motBeginBin = 4;
      static constexpr uint16_t motLowEndBin = 19; // ~55.7 BPM
      static constexpr uint16_t roiBeginBin = 14;  // ~41.0 BPM
      static constexpr uint16_t roiEndBin = 68;    // exclusive (~196.3 BPM last bin)
      static constexpr uint16_t roiLen = roiEndBin - roiBeginBin;

    private:
      struct Biquad2 {
        float z1_0 = 0.0f;
        float z2_0 = 0.0f;
        float z1_1 = 0.0f;
        float z2_1 = 0.0f;

        void Reset() {
          z1_0 = z2_0 = z1_1 = z2_1 = 0.0f;
        }
        float Step(float x, const float sos[2][6]);
      };

      int ProcessHeartRate();
      float CancelMotionInWindow(uint16_t winN, uint16_t oldestIdx);
      void ComputeRealFftMag(const float* in, uint16_t len, float* magOut, uint16_t numBins);

      // Ring buffers (chronological circular buffers of length windowLen)
      std::array<uint16_t, windowLen> rawHrs {};
      std::array<float, windowLen> yBp {};
      std::array<float, windowLen> axC {};
      std::array<float, windowLen> ayC {};
      std::array<float, windowLen> azC {};

      // Persistent streaming biquads (25 Hz causal Butterworth)
      Biquad2 filtHrs {};
      Biquad2 filtAx {};
      Biquad2 filtAy {};
      Biquad2 filtAz {};

      // HMM posterior over cardiac ROI bins (54 floats = 216 B)
      std::array<float, roiLen> posterior {};

      // Scratch working buffers kept as members (BSS) so HeartRateTask stack stays tiny.
      // gram[9][9] is only live inside CancelMotionInWindow(), before fftRe is touched.
      std::array<float, windowLen> workWin {};
      union {
        std::array<float, halfFftLen> fftRe {};
        std::array<std::array<float, 9>, 9> gram;
      };
      std::array<float, halfFftLen> fftIm {};
      std::array<float, roiEndBin> magPpg {};
      std::array<float, roiEndBin> magMot {};
      std::array<float, roiLen> spRoi {};
      std::array<float, roiLen> score {};
      std::array<float, roiLen> predPost {};

      // Acquisition / settling / contact state
      uint16_t writeIdx = 0;
      uint16_t sampleCount = 0;
      uint16_t samplesSinceEval = 0;
      uint8_t settleSamples = 0;
      uint8_t agcHoldSamples = 0;
      uint8_t offWristCount = 0;
      uint8_t lockStreak = 0;
      uint8_t unlockStreak = 0;
      bool initializedOffsets = false;
      bool enoughData = false;

      float hrsOffset = 0.0f;
      float prevHrsF = 0.0f;
      float axOffset = 0.0f;
      float ayOffset = 0.0f;
      float azOffset = 0.0f;

      // Tracker state
      float snrEma = 0.0f;
      float trackedBpm = 0.0f;
      bool locked = false;
      bool wasLocked = false;
    };
  }
}
