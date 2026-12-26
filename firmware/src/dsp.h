#pragma once
#include "radio_backend.h"

// On-device DSP: FFT spectrum, waterfall rows, channel occupancy and
// heuristic signal classification. Everything here runs on the ESP32 itself
// so the dashboard stays live even with no AI backend reachable.
namespace dsp {

// Iterative radix-2 FFT (in-place, float). n must be a power of two.
void fft(float* re, float* im, int n);

// Spectrum (dB, relative) from interleaved int16 I/Q. binsOut size = n/2.
void spectrumFromIQ(const int16_t* iq, size_t samples, int fftSize,
                    float sampleRateHz, uint32_t centerHz,
                    std::vector<SpectrumPoint>& out);

// Median of a copy — used as noise-floor estimate.
float medianOf(std::vector<float> v);

// Heuristic classifier for a stock-radio spectrum sweep.
bool classifySpectrum(const std::vector<SpectrumPoint>& spec, SignalClassification& out);

// RSSI → distance estimate (log-distance path loss, calibrated constants).
float rssiToDistanceM(float rssiDbm, float txPowerDbm = 0.0f, float pathLossExp = 2.2f);

// Band occupancy 0..1 for a frequency range within a sweep.
float occupancy(const std::vector<SpectrumPoint>& spec, uint32_t fMin, uint32_t fMax,
                float thresholdDbm);

}  // namespace dsp
