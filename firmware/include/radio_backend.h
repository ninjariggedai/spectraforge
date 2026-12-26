#pragma once
#include "spectraforge_config.h"
#include <vector>

// One normalized spectrum sample: frequency (Hz) + power (dBm-ish, relative
// where the hardware does not provide calibrated dBm — always flagged).
struct SpectrumPoint {
  uint32_t freqHz = 0;
  float    powerDbm = -120.0f;
  float    snrDb = 0.0f;
};

struct RadioInfo {
  RadioId  id = RadioId::None;
  String   name;
  bool     present = false;
  bool     healthy = false;
  String   detail;          // detection evidence, e.g. "PARTNUM=0x14 REV=0x04"
  uint32_t freqMinHz = 0;
  uint32_t freqMaxHz = 0;
  bool     canTransmit = false;
  bool     calibratedDbm = false;
};

struct SignalClassification {
  String   protocol;        // "Wi-Fi 802.11", "BLE", "Zigbee/802.15.4", "nRF24-like", "OOK/ASK", "FSK", "LoRa-like CSS", "Unknown"
  float    confidence = 0.0f;   // 0..1 heuristic confidence
  float    centerFreqMHz = 0.0f;
  float    bandwidthKHz = 0.0f;
  float    snrDb = 0.0f;
  String   notes;
};

// Abstract backend implemented by the stock radio, CC1101 and nRF24 drivers.
// The RadioManager owns instances and routes dashboard/AI requests to them,
// with failover: if a backend faults, the next healthy radio takes over.
class IRadioBackend {
 public:
  virtual ~IRadioBackend() = default;
  virtual RadioId id() const = 0;
  virtual RadioInfo info() = 0;
  // Probe hardware. Must be side-effect free on failure. Returns true if the
  // device answered with its expected signature.
  virtual bool detect() = 0;
  virtual bool begin() = 0;
  virtual void end() = 0;
  virtual bool healthy() = 0;
  // Tune center frequency (Hz). Returns true if the PLL/register accepted it.
  virtual bool tune(uint32_t freqHz) = 0;
  virtual uint32_t frequency() const = 0;
  // Sweep [freqMin,freqMax] in `steps` steps, filling points with RSSI/power.
  virtual bool scan(uint32_t freqMinHz, uint32_t freqMaxHz, uint16_t steps,
                    std::vector<SpectrumPoint>& out) = 0;
  // Capture one burst of IQ (stock radio only; others return false).
  virtual bool captureIQ(uint16_t samples, uint8_t rateCode,
                         std::vector<int16_t>& outIQ) { (void)samples; (void)rateCode; (void)outIQ; return false; }
  // Classify the signal at the current tuning (heuristic, on-device).
  virtual bool classify(SignalClassification& out) = 0;
  // Transmit a short raw packet (CC1101 / nRF24 / stock WiFi-frame path).
  virtual bool transmit(const uint8_t* data, size_t len, uint32_t freqHz) = 0;
};
