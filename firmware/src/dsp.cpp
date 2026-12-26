#include "dsp.h"
#include <cmath>
#include <algorithm>

namespace dsp {

void fft(float* re, float* im, int n) {
  // bit-reversal
  for (int i = 1, j = 0; i < n; i++) {
    int bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      std::swap(re[i], re[j]);
      std::swap(im[i], im[j]);
    }
  }
  for (int len = 2; len <= n; len <<= 1) {
    float ang = -2.0f * (float)M_PI / len;
    float wr = cosf(ang), wi = sinf(ang);
    for (int i = 0; i < n; i += len) {
      float cwr = 1.0f, cwi = 0.0f;
      for (int j = 0; j < len / 2; j++) {
        float ur = re[i + j], ui = im[i + j];
        float vr = re[i + j + len / 2] * cwr - im[i + j + len / 2] * cwi;
        float vi = re[i + j + len / 2] * cwi + im[i + j + len / 2] * cwr;
        re[i + j] = ur + vr;
        im[i + j] = ui + vi;
        re[i + j + len / 2] = ur - vr;
        im[i + j + len / 2] = ui - vi;
        float nwr = cwr * wr - cwi * wi;
        cwi = cwr * wi + cwi * wr;
        cwr = nwr;
      }
    }
  }
}

float medianOf(std::vector<float> v) {
  if (v.empty()) return -120.0f;
  size_t n = v.size() / 2;
  std::nth_element(v.begin(), v.begin() + n, v.end());
  return v[n];
}

void spectrumFromIQ(const int16_t* iq, size_t samples, int fftSize,
                    float sampleRateHz, uint32_t centerHz,
                    std::vector<SpectrumPoint>& out) {
  out.clear();
  if (!iq || samples < 4 || fftSize < 16) return;
  int n = fftSize;
  while (n > (int)samples) n >>= 1;  // shrink to available data
  if (n < 16) return;
  std::vector<float> re(n), im(n, 0.0f);
  for (int i = 0; i < n; i++) {
    float w = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / (n - 1));  // Hann
    re[i] = (float)iq[2 * i] * w;
    im[i] = (float)iq[2 * i + 1] * w;
  }
  fft(re.data(), im.data(), n);
  std::vector<float> mag(n / 2);
  float peak = 0.0f;
  for (int i = 0; i < n / 2; i++) {
    float m = sqrtf(re[i] * re[i] + im[i] * im[i]) / n;
    mag[i] = 20.0f * log10f(m + 1e-9f);
    if (mag[i] > peak) peak = mag[i];
  }
  float floorDb = medianOf(mag);
  // Normalize so noise floor ≈ -95 dBm-ish scale (relative, flagged uncalibrated).
  float offset = -95.0f - floorDb;
  out.reserve(n / 2);
  for (int i = 0; i < n / 2; i++) {
    SpectrumPoint p;
    float f = centerHz - sampleRateHz / 2.0f + sampleRateHz * (float)i / n;
    p.freqHz = (uint32_t)(f < 0 ? 0 : f);
    p.powerDbm = mag[i] + offset;
    p.snrDb = (mag[i] + offset) - (-95.0f);
    out.push_back(p);
  }
}

bool classifySpectrum(const std::vector<SpectrumPoint>& spec, SignalClassification& out) {
  if (spec.size() < 8) return false;
  std::vector<float> powers;
  powers.reserve(spec.size());
  float peak = -1e9f, sum = 0;
  uint32_t peakFreq = 0;
  for (auto& p : spec) {
    powers.push_back(p.powerDbm);
    sum += p.powerDbm;
    if (p.powerDbm > peak) { peak = p.powerDbm; peakFreq = p.freqHz; }
  }
  float mean = sum / spec.size();
  float floorDb = medianOf(powers);
  float snr = peak - floorDb;
  out.centerFreqMHz = peakFreq / 1e6f;
  out.snrDb = snr;
  // Occupied bandwidth: contiguous bins above floor + 6 dB around the peak.
  float thr = floorDb + 6.0f;
  int pk = 0;
  for (size_t i = 0; i < spec.size(); i++) if (spec[i].powerDbm == peak) pk = (int)i;
  int lo = pk, hi = pk;
  while (lo > 0 && spec[lo - 1].powerDbm > thr) lo--;
  while (hi + 1 < (int)spec.size() && spec[hi + 1].powerDbm > thr) hi++;
  float binHz = spec.size() > 1 ? (float)(spec[1].freqHz - spec[0].freqHz) : 0.0f;
  float bwKHz = (hi - lo + 1) * binHz / 1000.0f;
  out.bandwidthKHz = bwKHz;

  if (snr < 4.0f) {
    out.protocol = "Noise floor";
    out.confidence = 0.9f;
    out.notes = "peak only " + String(snr, 1) + " dB above median floor";
  } else if (bwKHz > 12000 && bwKHz < 28000) {
    out.protocol = "Wi-Fi 802.11-like (wideband)";
    out.confidence = 0.7f;
    out.notes = "wide flat occupancy ~" + String(bwKHz / 1000.0f, 1) + " MHz";
  } else if (bwKHz > 1200 && bwKHz < 3500) {
    out.protocol = "BLE / Zigbee-like (2 MHz class)";
    out.confidence = 0.55f;
    out.notes = "narrowband ~" + String(bwKHz / 1000.0f, 1) + " MHz carrier";
  } else if (bwKHz < 600) {
    out.protocol = "Narrowband carrier (CW/FSK-like)";
    out.confidence = 0.5f;
    out.notes = "spectrally concentrated, bw ~" + String(bwKHz, 0) + " kHz";
  } else {
    out.protocol = "Unknown emitter";
    out.confidence = 0.35f;
    out.notes = "SNR " + String(snr, 1) + " dB, occupied bw " + String(bwKHz, 0) + " kHz";
  }
  (void)mean;
  return true;
}

float rssiToDistanceM(float rssiDbm, float txPowerDbm, float pathLossExp) {
  // Reference: 0 dBm at 1 m in free space ≈ -40 dBm at 2.4 GHz (Friis, 1 m).
  const float refDbmAt1m = -40.0f;
  float pl = refDbmAt1m - (rssiDbm - txPowerDbm);
  if (pl < 0) pl = 0;
  return powf(10.0f, pl / (10.0f * pathLossExp));
}

float occupancy(const std::vector<SpectrumPoint>& spec, uint32_t fMin, uint32_t fMax,
                float thresholdDbm) {
  int total = 0, hot = 0;
  for (auto& p : spec) {
    if (p.freqHz >= fMin && p.freqHz <= fMax) {
      total++;
      if (p.powerDbm > thresholdDbm) hot++;
    }
  }
  return total ? (float)hot / total : 0.0f;
}

}  // namespace dsp
