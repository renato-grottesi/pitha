#include "components/heartrate/Ppg.h"
#include <algorithm>
#include <cmath>
#include <cstring>

using namespace Pinetime::Controllers;

namespace {
  constexpr float kTwoPi = 6.28318530717958647692f;
  constexpr float kInv1024 = 1.0f / 1024.0f;
  constexpr float kRayleighMedToMeanPwr = 1.44269504f; // 1 / ln(2)

  // Exact 25 Hz 2nd-order Butterworth bandpass SOS coefficients (scipy.signal.butter):
  // Cardiac band: 0.65 - 3.60 Hz (39 - 216 BPM)
  constexpr float kSosBp25[2][6] = {
    {0.08882610f, 0.17765220f, 0.08882610f, 1.0f, -0.98005842f, 0.43159965f},
    {1.00000000f, -2.00000000f, 1.00000000f, 1.0f, -1.78879265f, 0.81929680f},
  };

  // Accel macro-motion band: 0.20 - 3.60 Hz (12 - 216 BPM)
  constexpr float kSosAcc25[2][6] = {
    {0.11198269f, 0.22396538f, 0.11198269f, 1.0f, -0.85797097f, 0.32648824f},
    {1.00000000f, -2.00000000f, 1.00000000f, 1.0f, -1.92949111f, 0.93217855f},
  };

  constexpr int kHmmHalfWidth = 8;

  float SmallMedian(const float* data, int n) {
    if (n <= 0) {
      return 0.0f;
    }
    float tmp[Ppg::roiEndBin];
    const int clamped = std::min(n, static_cast<int>(Ppg::roiEndBin));
    std::memcpy(tmp, data, static_cast<size_t>(clamped) * sizeof(float));
    const int mid = clamped / 2;
    std::nth_element(tmp, tmp + mid, tmp + clamped);
    if ((clamped & 1) != 0) {
      return tmp[mid];
    }
    const float hi = tmp[mid];
    const float lo = *std::max_element(tmp, tmp + mid);
    return 0.5f * (lo + hi);
  }

  float MedianAbsWithScratch(const float* data, int n, float* scratch) {
    if (n <= 0) {
      return 0.0f;
    }
    for (int i = 0; i < n; ++i) {
      scratch[i] = std::fabs(data[i]);
    }
    const int mid = n / 2;
    std::nth_element(scratch, scratch + mid, scratch + n);
    return scratch[mid];
  }

  bool CholeskySolve(std::array<std::array<float, 9>, 9>& g, float* b, float* x, int dim) {
    for (int i = 0; i < dim; ++i) {
      for (int j = 0; j <= i; ++j) {
        float sum = g[i][j];
        for (int k = 0; k < j; ++k) {
          sum -= g[i][k] * g[j][k];
        }
        if (i == j) {
          if (sum <= 1e-9f) {
            return false;
          }
          g[i][j] = std::sqrt(sum);
        } else {
          g[i][j] = sum / g[j][j];
        }
      }
    }
    for (int i = 0; i < dim; ++i) {
      float sum = b[i];
      for (int k = 0; k < i; ++k) {
        sum -= g[i][k] * x[k];
      }
      x[i] = sum / g[i][i];
    }
    for (int i = dim - 1; i >= 0; --i) {
      float sum = x[i];
      for (int k = i + 1; k < dim; ++k) {
        sum -= g[k][i] * x[k];
      }
      x[i] = sum / g[i][i];
    }
    return true;
  }

  struct MotionBasisStepper {
    struct Bq2 {
      float z1_0 = 0.0f, z2_0 = 0.0f, z1_1 = 0.0f, z2_1 = 0.0f;
      float Step(float x) {
        const float y0 = kSosBp25[0][0] * x + z1_0;
        z1_0 = kSosBp25[0][1] * x - kSosBp25[0][4] * y0 + z2_0;
        z2_0 = kSosBp25[0][2] * x - kSosBp25[0][5] * y0;
        const float y1 = kSosBp25[1][0] * y0 + z1_1;
        z1_1 = kSosBp25[1][1] * y0 - kSosBp25[1][4] * y1 + z2_1;
        z2_1 = kSosBp25[1][2] * y0 - kSosBp25[1][5] * y1;
        return y1;
      }
    };

    Bq2 filt[6] {}; // ax, ay, az, ax^2, ay^2, az^2
    float lag1[3] {};
    float lag2[3] {};

    void Reset() {
      *this = MotionBasisStepper {};
    }

    // Lean 9-column motion basis: linear [ax, ay, az] x lags {0, 2} + quadratic [ax^2, ay^2, az^2] (lag 0).
    // Keeps degrees of freedom low (9 vs ~36 effective DOF in 6s window) so it cancels real motion
    // without overfitting and eroding a clean 120+ BPM cardiac peak!
    void Step(float ax, float ay, float az, float outRow[9]) {
      const float lin[3] = {filt[0].Step(ax), filt[1].Step(ay), filt[2].Step(az)};
      for (int c = 0; c < 3; ++c) {
        outRow[2 * c] = lin[c];
        outRow[2 * c + 1] = lag2[c];
        lag2[c] = lag1[c];
        lag1[c] = lin[c];
      }
      outRow[6] = filt[3].Step(ax * ax);
      outRow[7] = filt[4].Step(ay * ay);
      outRow[8] = filt[5].Step(az * az);
    }
  };
}

float Ppg::Biquad2::Step(float x, const float sos[2][6]) {
  const float y0 = sos[0][0] * x + z1_0;
  z1_0 = sos[0][1] * x - sos[0][4] * y0 + z2_0;
  z2_0 = sos[0][2] * x - sos[0][5] * y0;

  const float y1 = sos[1][0] * y0 + z1_1;
  z1_1 = sos[1][1] * y0 - sos[1][4] * y1 + z2_1;
  z2_1 = sos[1][2] * y0 - sos[1][5] * y1;
  return y1;
}

Ppg::Ppg() {
  Reset(true);
}

void Ppg::NotifyGainChanged() {
  // Hold for 5 samples (200 ms) while HRS3300 settles to the new gain/current,
  // then cleanly reset filtHrs and re-anchor hrsOffset so ZERO step transient rings at 42 BPM!
  agcHoldSamples = 5;
}

void Ppg::Reset(bool resetDaqBuffer) {
  if (resetDaqBuffer) {
    rawHrs.fill(0);
    yBp.fill(0.0f);
    axC.fill(0.0f);
    ayC.fill(0.0f);
    azC.fill(0.0f);
    filtHrs.Reset();
    filtAx.Reset();
    filtAy.Reset();
    filtAz.Reset();
    writeIdx = 0;
    sampleCount = 0;
    samplesSinceEval = 0;
    settleSamples = 25; // 1.0 s startup settling (avoids initial turn-on ramp ringing)
    agcHoldSamples = 0;
    offWristCount = 0;
    initializedOffsets = false;
    enoughData = false;
    hrsOffset = 0.0f;
    prevHrsF = 0.0f;
    axOffset = 0.0f;
    ayOffset = 0.0f;
    azOffset = 0.0f;
  }

  posterior.fill(1.0f / static_cast<float>(roiLen));
  snrEma = 0.0f;
  trackedBpm = 0.0f;
  lockStreak = 0;
  unlockStreak = 0;
  locked = false;
  wasLocked = false;
}

int8_t Ppg::Preprocess(uint16_t hrs, uint16_t als, int16_t ax, int16_t ay, int16_t az) {
  const bool offWristSample = (hrs < 120U) || (als > 3500U && als > hrs);
  if (offWristSample) {
    if (offWristCount < 25U) {
      offWristCount++;
    }
  } else {
    offWristCount = 0;
  }

  const float axG = static_cast<float>(ax) * kInv1024;
  const float ayG = static_cast<float>(ay) * kInv1024;
  const float azG = static_cast<float>(az) * kInv1024;
  const float hrsF = static_cast<float>(hrs);

  if (!initializedOffsets || settleSamples > 0) {
    hrsOffset = hrsF;
    prevHrsF = hrsF;
    axOffset = axG;
    ayOffset = ayG;
    azOffset = azG;
    initializedOffsets = true;
    if (settleSamples > 0) {
      settleSamples--;
    }
    filtHrs.Reset();
    filtAx.Reset();
    filtAy.Reset();
    filtAz.Reset();

    rawHrs[writeIdx] = hrs;
    yBp[writeIdx] = 0.0f;
    axC[writeIdx] = 0.0f;
    ayC[writeIdx] = 0.0f;
    azC[writeIdx] = 0.0f;
  } else if (agcHoldSamples > 0) {
    // Cleanly absorb AGC gain step: reset HRS biquad state and re-anchor offset so zero step rings at 42 BPM!
    hrsOffset = hrsF;
    prevHrsF = hrsF;
    filtHrs.Reset();
    agcHoldSamples--;

    rawHrs[writeIdx] = hrs;
    yBp[writeIdx] = 0.0f;
    axC[writeIdx] = filtAx.Step(axG - axOffset, kSosAcc25);
    ayC[writeIdx] = filtAy.Step(ayG - ayOffset, kSosAcc25);
    azC[writeIdx] = filtAz.Step(azG - azOffset, kSosAcc25);
  } else {
    // Guard against sudden impossible single-sample step discontinuities (e.g. strap snap / finger lift > 6% of DC)
    // while leaving normal PPG (< 1% per sample) and smooth motion waves 100% linear for Ridge LS.
    const float jump = hrsF - prevHrsF;
    const float maxPhysStep = std::max(350.0f, 0.06f * std::max(hrsF, prevHrsF));
    if (std::fabs(jump) > maxPhysStep) {
      hrsOffset += jump;
    }
    prevHrsF = hrsF;

    rawHrs[writeIdx] = hrs;
    yBp[writeIdx] = filtHrs.Step(hrsF - hrsOffset, kSosBp25);
    axC[writeIdx] = filtAx.Step(axG - axOffset, kSosAcc25);
    ayC[writeIdx] = filtAy.Step(ayG - ayOffset, kSosAcc25);
    azC[writeIdx] = filtAz.Step(azG - azOffset, kSosAcc25);
  }

  writeIdx++;
  if (writeIdx >= windowLen) {
    writeIdx = 0;
  }
  if (sampleCount < windowLen) {
    sampleCount++;
  }
  samplesSinceEval++;

  if (offWristCount >= 25U) {
    return 1;
  }
  return 0;
}

int Ppg::HeartRate() {
  if (sampleCount < minWindowLen) {
    return enoughData ? 0 : -2;
  }

  if (!enoughData) {
    enoughData = true;
    samplesSinceEval = 0;
    return ProcessHeartRate();
  }

  if (samplesSinceEval < stepSamples) {
    return 0;
  }
  samplesSinceEval = 0;
  return ProcessHeartRate();
}

// Returns variance reduction R^2 achieved by lean 9-column motion regression.
// Only mutates workWin when accel genuinely explains >= 45% of PPG variance (far above random 9/36 DOF floor),
// preventing overfitting from eroding clean high-HR (115+ BPM) signals during exercise!
float Ppg::CancelMotionInWindow(uint16_t winN, uint16_t oldestIdx) {
  float yEnergy = 0.0f;
  for (uint16_t n = 0; n < winN; ++n) {
    yEnergy += workWin[n] * workWin[n];
  }
  if (yEnergy <= 1e-6f) {
    return 0.0f;
  }

  float colSumSq[9] {};
  float row[9] {};
  MotionBasisStepper stepper;
  stepper.Reset();
  for (uint16_t n = 0; n < winN; ++n) {
    const uint16_t idx = (oldestIdx + n) % windowLen;
    stepper.Step(axC[idx], ayC[idx], azC[idx], row);
    for (int c = 0; c < 9; ++c) {
      colSumSq[c] += row[c] * row[c];
    }
  }

  uint8_t activeCols[9] {};
  float invRms[9] {};
  int dim = 0;
  const float invN = 1.0f / static_cast<float>(winN);
  for (int c = 0; c < 9; ++c) {
    const float rms = std::sqrt(colSumSq[c] * invN);
    if (rms > 1e-4f) {
      activeCols[dim] = static_cast<uint8_t>(c);
      invRms[dim] = 1.0f / rms;
      dim++;
    }
  }
  if (dim == 0) {
    return 0.0f;
  }

  for (int i = 0; i < dim; ++i) {
    for (int j = 0; j <= i; ++j) {
      gram[i][j] = 0.0f;
    }
  }
  float xty[9] {};
  float xn[9] {};
  stepper.Reset();
  for (uint16_t n = 0; n < winN; ++n) {
    const uint16_t idx = (oldestIdx + n) % windowLen;
    stepper.Step(axC[idx], ayC[idx], azC[idx], row);
    const float yn = workWin[n];
    for (int i = 0; i < dim; ++i) {
      const float xi = row[activeCols[i]] * invRms[i];
      xn[i] = xi;
      xty[i] += xi * yn;
      for (int j = 0; j <= i; ++j) {
        gram[i][j] += xi * xn[j];
      }
    }
  }

  const float ridge = 0.05f * static_cast<float>(winN);
  for (int i = 0; i < dim; ++i) {
    gram[i][i] += ridge;
  }

  float beta[9] {};
  if (!CholeskySolve(gram, xty, beta, dim)) {
    return 0.0f;
  }

  float residEnergy = 0.0f;
  stepper.Reset();
  for (uint16_t n = 0; n < winN; ++n) {
    const uint16_t idx = (oldestIdx + n) % windowLen;
    stepper.Step(axC[idx], ayC[idx], azC[idx], row);
    float pred = 0.0f;
    for (int i = 0; i < dim; ++i) {
      pred += beta[i] * (row[activeCols[i]] * invRms[i]);
    }
    const float res = workWin[n] - pred;
    fftRe[n] = res;
    residEnergy += res * res;
  }

  const float r2 = 1.0f - (residEnergy / yEnergy);
  if (r2 < 0.45f) {
    return r2;
  }

  for (uint16_t n = 0; n < winN; ++n) {
    workWin[n] = fftRe[n];
  }

  const float mad = MedianAbsWithScratch(workWin.data(), winN, fftRe.data()) * 1.4826f;
  if (mad > 1e-6f) {
    const float lim = 3.0f * mad;
    const float invLim = 1.0f / lim;
    for (uint16_t n = 0; n < winN; ++n) {
      const float r = workWin[n] * invLim;
      workWin[n] = workWin[n] / std::sqrt(1.0f + r * r);
    }
  }
  return r2;
}

void Ppg::ComputeRealFftMag(const float* in, uint16_t len, float* magOut, uint16_t numBins) {
  for (uint16_t k = 0; k < halfFftLen; ++k) {
    const uint16_t i0 = static_cast<uint16_t>(2U * k);
    const uint16_t i1 = static_cast<uint16_t>(i0 + 1U);
    fftRe[k] = (i0 < len) ? in[i0] : 0.0f;
    fftIm[k] = (i1 < len) ? in[i1] : 0.0f;
  }

  uint16_t j = 0;
  for (uint16_t i = 0; i < halfFftLen - 1; ++i) {
    if (i < j) {
      std::swap(fftRe[i], fftRe[j]);
      std::swap(fftIm[i], fftIm[j]);
    }
    uint16_t k = halfFftLen >> 1;
    while (k <= j) {
      j -= k;
      k >>= 1;
    }
    j += k;
  }

  for (uint16_t stageLen = 2; stageLen <= halfFftLen; stageLen <<= 1) {
    const uint16_t half = stageLen >> 1;
    const float theta = -kTwoPi / static_cast<float>(stageLen);
    const float wStepRe = std::cos(theta);
    const float wStepIm = std::sin(theta);
    for (uint16_t base = 0; base < halfFftLen; base += stageLen) {
      float wRe = 1.0f;
      float wIm = 0.0f;
      for (uint16_t m = 0; m < half; ++m) {
        const uint16_t idx0 = base + m;
        const uint16_t idx1 = idx0 + half;
        const float tRe = wRe * fftRe[idx1] - wIm * fftIm[idx1];
        const float tIm = wRe * fftIm[idx1] + wIm * fftRe[idx1];
        fftRe[idx1] = fftRe[idx0] - tRe;
        fftIm[idx1] = fftIm[idx0] - tIm;
        fftRe[idx0] += tRe;
        fftIm[idx0] += tIm;
        const float nextWRe = wRe * wStepRe - wIm * wStepIm;
        wIm = wRe * wStepIm + wIm * wStepRe;
        wRe = nextWRe;
      }
    }
  }

  if (numBins > 0) {
    magOut[0] = std::fabs(fftRe[0] + fftIm[0]);
  }
  const float twStepAngle = -kTwoPi / static_cast<float>(fftLen);
  const float twStepRe = std::cos(twStepAngle);
  const float twStepIm = std::sin(twStepAngle);
  float twRe = twStepRe;
  float twIm = twStepIm;
  for (uint16_t k = 1; k < numBins; ++k) {
    const uint16_t conjIdx = static_cast<uint16_t>(halfFftLen - k);
    const float zeRe = 0.5f * (fftRe[k] + fftRe[conjIdx]);
    const float zeIm = 0.5f * (fftIm[k] - fftIm[conjIdx]);
    const float zoRe = 0.5f * (fftIm[k] + fftIm[conjIdx]);
    const float zoIm = -0.5f * (fftRe[k] - fftRe[conjIdx]);
    const float xRe = zeRe + (twRe * zoRe - twIm * zoIm);
    const float xIm = zeIm + (twRe * zoIm + twIm * zoRe);
    magOut[k] = std::sqrt(xRe * xRe + xIm * xIm);

    const float nextTwRe = twRe * twStepRe - twIm * twStepIm;
    twIm = twRe * twStepIm + twIm * twStepRe;
    twRe = nextTwRe;
  }
}

int Ppg::ProcessHeartRate() {
  const uint16_t winN = sampleCount; // 150..200
  const uint16_t oldestIdx = (writeIdx + windowLen - winN) % windowLen;

  // 1. Check raw signal presence & non-flatline + compute window accel RMS
  float rawMean = 0.0f;
  for (uint16_t n = 0; n < winN; ++n) {
    const uint16_t idx = (oldestIdx + n) % windowLen;
    rawMean += static_cast<float>(rawHrs[idx]);
  }
  rawMean /= static_cast<float>(winN);

  float rawVar = 0.0f;
  float accSumSq = 0.0f;
  for (uint16_t n = 0; n < winN; ++n) {
    const uint16_t idx = (oldestIdx + n) % windowLen;
    const float d = static_cast<float>(rawHrs[idx]) - rawMean;
    rawVar += d * d;
    accSumSq += axC[idx] * axC[idx] + ayC[idx] * ayC[idx] + azC[idx] * azC[idx];
    workWin[n] = yBp[idx];
  }
  const float rawStd = std::sqrt(rawVar / static_cast<float>(winN));
  const float accRms = std::sqrt(accSumSq / static_cast<float>(winN));

  if (rawMean < 120.0f || rawStd < 0.25f) {
    const bool hadLock = wasLocked;
    Reset(false);
    return hadLock ? -1 : 0;
  }

  // 2. Motion regression ONLY when wrist is genuinely moving (> 0.08g) AND accel strongly explains PPG (R^2 >= 0.45)
  if (accRms > 0.08f) {
    CancelMotionInWindow(winN, oldestIdx);
  }

  // 2b. Outlier-only soft clipping: if an isolated wrist adjustment transient is still tailing out
  // of the window (max > 4.5 * MAD), smoothly clamp just the outlier so clean beats lock immediately!
  {
    const float mad = MedianAbsWithScratch(workWin.data(), winN, fftRe.data()) * 1.4826f;
    if (mad > 1e-6f) {
      float peakAbs = 0.0f;
      for (uint16_t n = 0; n < winN; ++n) {
        const float a = std::fabs(workWin[n]);
        if (a > peakAbs) {
          peakAbs = a;
        }
      }
      if (peakAbs > 4.5f * mad) {
        const float lim = 3.2f * mad;
        const float invLim = 1.0f / lim;
        for (uint16_t n = 0; n < winN; ++n) {
          const float r = workWin[n] * invLim;
          workWin[n] = workWin[n] / std::sqrt(1.0f + r * r);
        }
      }
    }
  }

  // 3. Apply Hann window & compute 512-pt Real FFT magnitude of PPG
  const float hannScale = kTwoPi / static_cast<float>(winN - 1U);
  for (uint16_t n = 0; n < winN; ++n) {
    const float w = 0.5f * (1.0f - std::cos(hannScale * static_cast<float>(n)));
    workWin[n] *= w;
  }
  ComputeRealFftMag(workWin.data(), winN, magPpg.data(), roiEndBin);

  // Save sub-ROI bin 13 (38.1 BPM) to reject monotonic low-frequency drift skirts leaking into 41-47 BPM!
  const float subRoiBinMag = magPpg[roiBeginBin - 1];
  for (uint16_t i = 0; i < roiLen; ++i) {
    spRoi[i] = magPpg[roiBeginBin + i];
  }

  // Suppress descending skirt of sub-40 BPM drift (prevents fake <50 BPM locks from wrist tilt / breathing!)
  if (subRoiBinMag > spRoi[0]) {
    uint16_t k = 0;
    float prevMag = subRoiBinMag;
    while (k < 5 && spRoi[k] <= prevMag) {
      prevMag = spRoi[k];
      spRoi[k] *= 0.25f;
      k++;
    }
  }

  // 4. Self-calibrating 1/f spectral flattener ONLY under vigorous motion (never tilts resting/light motion!)
  if (accRms > 0.25f) {
    const float medLo = SmallMedian(&spRoi[0], 18);
    const float medHi = SmallMedian(&spRoi[20], 30);
    if (medLo > medHi * 1.25f && medHi > 1e-6f) {
      constexpr float kLogBandRatio = 0.736932f;
      float pExp = std::log(medLo / medHi) / kLogBandRatio;
      pExp = std::clamp(pExp, 0.0f, 1.15f);
      for (uint16_t i = 0; i < roiLen; ++i) {
        const float fBpm = static_cast<float>(roiBeginBin + i) * freqResBpm;
        spRoi[i] *= std::exp(pExp * std::log(fBpm * (1.0f / 95.0f)));
      }
    }
  }

  const float preNotchMed = SmallMedian(spRoi.data(), roiLen) + 1e-9f;
  const float rayleighNoisePwr = kRayleighMedToMeanPwr * (preNotchMed * preNotchMed);

  // 5. Spectral accel suppression ONLY during genuine exercise/walking (accRms > 0.16g).
  //    Never touches everyday wrist holding (< 0.14g) and only notches strong accel peaks/harmonics (never touches clean 120+ BPM!).
  if (accRms > 0.16f) {
    const float motionGain = std::min(1.0f, (accRms - 0.16f) / 0.12f);
    magMot.fill(0.0f);

    const std::array<float, windowLen>* axes[3] = {&axC, &ayC, &azC};
    for (int a = 0; a < 3; ++a) {
      for (uint16_t n = 0; n < winN; ++n) {
        const uint16_t idx = (oldestIdx + n) % windowLen;
        const float w = 0.5f * (1.0f - std::cos(hannScale * static_cast<float>(n)));
        workWin[n] = (*axes[a])[idx] * w;
      }
      ComputeRealFftMag(workWin.data(), winN, magPpg.data(), roiEndBin);
      for (uint16_t b = motBeginBin; b < roiEndBin; ++b) {
        magMot[b] += magPpg[b];
      }
    }

    const int motBandLen = roiEndBin - motBeginBin;
    float motMax = 0.0f;
    for (uint16_t b = motBeginBin; b < roiEndBin; ++b) {
      if (magMot[b] > motMax) {
        motMax = magMot[b];
      }
    }
    const float motMed = SmallMedian(&magMot[motBeginBin], motBandLen);
    const float m1Scale = std::max({motMed, 0.08f * motMax, 1e-9f});

    for (uint16_t i = 0; i < roiLen; ++i) {
      predPost[i] = magMot[roiBeginBin + i] / m1Scale;
    }

    // Project 2nd/3rd/4th harmonics of dominant slow motion (e.g. 23 BPM stepping -> 46, 69, 92 BPM)
    if (accRms > 0.18f) {
      for (uint16_t b = motBeginBin + 1; b < motLowEndBin; ++b) {
        const float v = magMot[b] / m1Scale;
        if (v > 4.0f && magMot[b] >= magMot[b - 1] && magMot[b] >= magMot[b + 1]) {
          const float f0 = static_cast<float>(b) * freqResBpm;
          for (int mult = 2; mult <= 4; ++mult) {
            const float fh = f0 * static_cast<float>(mult);
            if (fh < 41.0f || fh > 198.0f) {
              continue;
            }
            const float bw = 3.2f + 0.6f * static_cast<float>(mult);
            const float invTwoBw2 = 0.5f / (bw * bw);
            const float amp = v / (0.65f * static_cast<float>(mult));
            for (uint16_t i = 0; i < roiLen; ++i) {
              const float fBpm = static_cast<float>(roiBeginBin + i) * freqResBpm;
              const float diff = fBpm - fh;
              const float proj = amp * std::exp(-diff * diff * invTwoBw2);
              if (proj > predPost[i]) {
                predPost[i] = proj;
              }
            }
          }
        }
      }
    }

    for (uint16_t i = 0; i < roiLen; ++i) {
      const float excess = predPost[i] - 3.0f;
      if (excess > 0.0f) {
        const float t = 0.70f * excess;
        spRoi[i] /= (1.0f + motionGain * t * t);
      }
    }
  }

  // 6. Safe harmonic reinforcement: S(f) + 0.30 * min(S(f), S(2f))
  float maxPwr = 0.0f;
  for (uint16_t i = 0; i < roiLen; ++i) {
    const float p = spRoi[i] * spRoi[i];
    if (p > maxPwr) {
      maxPwr = p;
    }
  }
  const float framePwrSnr = maxPwr / rayleighNoisePwr;
  const float cappedSnr = std::min(framePwrSnr, 40.0f);
  snrEma = (snrEma <= 0.0f) ? cappedSnr : (0.68f * snrEma + 0.32f * cappedSnr);

  float maxScore = 0.0f;
  for (uint16_t i = 0; i < roiLen; ++i) {
    const float snrI = spRoi[i] / preNotchMed;
    float sc = snrI;
    const uint16_t bin2 = static_cast<uint16_t>(2U * (roiBeginBin + i));
    if (bin2 < roiEndBin) {
      const float snr2 = spRoi[bin2 - roiBeginBin] / preNotchMed;
      sc += 0.30f * std::min(snrI, snr2);
    }
    if (sc > 8.0f) {
      sc = 8.0f;
    }
    score[i] = sc;
    if (sc > maxScore) {
      maxScore = sc;
    }
  }

  // 7. 1D Bayesian HMM Predict (Toeplitz Gaussian kernel, sigma = 6.5 BPM) + Update
  float kernel[kHmmHalfWidth + 1];
  constexpr float invTwoSig2 = 0.5f / (6.5f * 6.5f);
  for (int d = 0; d <= kHmmHalfWidth; ++d) {
    const float db = static_cast<float>(d) * freqResBpm;
    kernel[d] = std::exp(-db * db * invTwoSig2);
  }

  predPost.fill(0.0f);
  constexpr float uniformFloor = 0.04f / static_cast<float>(roiLen);
  for (int i = 0; i < static_cast<int>(roiLen); ++i) {
    const float pPrev = posterior[i];
    if (pPrev <= 1e-7f) {
      continue;
    }
    const int jLo = std::max(0, i - kHmmHalfWidth);
    const int jHi = std::min(static_cast<int>(roiLen) - 1, i + kHmmHalfWidth);
    float rowSum = 0.0f;
    for (int j = jLo; j <= jHi; ++j) {
      rowSum += kernel[std::abs(j - i)];
    }
    const float scale = 0.96f * pPrev / rowSum;
    for (int j = jLo; j <= jHi; ++j) {
      predPost[j] += scale * kernel[std::abs(j - i)];
    }
  }
  for (uint16_t j = 0; j < roiLen; ++j) {
    predPost[j] += uniformFloor;
  }

  float beta = (accRms <= 0.12f) ? 0.75f : 0.60f;
  if (framePwrSnr < 5.2f) {
    beta *= 0.20f;
  }

  float postSum = 0.0f;
  for (uint16_t i = 0; i < roiLen; ++i) {
    const float lik = std::exp(beta * (score[i] - maxScore));
    posterior[i] = predPost[i] * lik;
    postSum += posterior[i];
  }
  if (postSum > 1e-12f) {
    const float invSum = 1.0f / postSum;
    for (uint16_t i = 0; i < roiLen; ++i) {
      posterior[i] *= invSum;
    }
  } else {
    posterior.fill(1.0f / static_cast<float>(roiLen));
  }

  // 8. MAP estimate with log-parabolic sub-bin interpolation + hysteretic lock gate
  uint16_t bestI = 0;
  float bestP = posterior[0];
  for (uint16_t i = 1; i < roiLen; ++i) {
    if (posterior[i] > bestP) {
      bestP = posterior[i];
      bestI = i;
    }
  }

  float estBpm = static_cast<float>(roiBeginBin + bestI) * freqResBpm;
  if (bestI > 0 && bestI + 1 < roiLen) {
    const float y0 = std::log(posterior[bestI - 1] + 1e-12f);
    const float y1 = std::log(posterior[bestI] + 1e-12f);
    const float y2 = std::log(posterior[bestI + 1] + 1e-12f);
    const float denom = y0 - 2.0f * y1 + y2;
    if (std::fabs(denom) > 1e-6f) {
      const float delta = std::clamp(0.5f * (y0 - y2) / denom, -0.5f, 0.5f);
      estBpm += delta * freqResBpm;
    }
  }

  float conf = 0.0f;
  for (uint16_t i = 0; i < roiLen; ++i) {
    const float fBpm = static_cast<float>(roiBeginBin + i) * freqResBpm;
    if (std::fabs(fBpm - estBpm) <= 9.0f) {
      conf += posterior[i];
    }
  }

  // Practical wrist-wear lock gate with 2s acquire streak (rejects single-frame white noise)
  // and 3s drop tolerance (prevents flickering to --- on brief 1-2s hand shifts)
  constexpr float kLockSnr = 7.5f;
  constexpr float kHoldSnr = 4.2f;
  if (!locked) {
    if (conf >= 0.45f && snrEma >= kLockSnr) {
      if (++lockStreak >= 2U || snrEma >= 14.0f) {
        locked = true;
        lockStreak = 0;
        unlockStreak = 0;
        trackedBpm = estBpm;
      }
    } else {
      lockStreak = 0;
    }
  } else {
    if (conf < 0.20f || snrEma < kHoldSnr) {
      if (++unlockStreak >= 3U) {
        locked = false;
        unlockStreak = 0;
        trackedBpm = 0.0f;
      }
    } else {
      unlockStreak = 0;
      trackedBpm = 0.55f * trackedBpm + 0.45f * estBpm;
    }
  }

  if (locked) {
    wasLocked = true;
    return static_cast<int>(trackedBpm + 0.5f);
  }
  if (wasLocked) {
    wasLocked = false;
    return -1;
  }
  return 0;
}
