#pragma once
#include "radio_backend.h"
#include <WiFi.h>

// Stock-antenna radio backend.
// Primary path: the undocumented IQ dump engine discovered by ESPARGOS
// (ESP-SDR). The modem's ADC samples are DMA'd into a reserved SRAM bank;
// we run the documented register sequence for ESP32 / ESP32-C3, self-test
// it, and on ANY failure permanently degrade to the fallback path:
// WiFi promiscuous capture + BLE scan imaging (still fully useful).
// Secondary path (fallback): WiFi channel survey (RSSI per channel),
// BLE advertisement survey, and 802.11 frame classification.
class StockRadio : public IRadioBackend {
 public:
  RadioId id() const override { return RadioId::Stock; }
  RadioInfo info() override;
  bool detect() override;   // always true: the chip is its own radio
  bool begin() override;
  void end() override;
  bool healthy() override { return _begun; }
  bool tune(uint32_t freqHz) override;
  uint32_t frequency() const override { return _freqHz; }
  bool scan(uint32_t freqMinHz, uint32_t freqMaxHz, uint16_t steps,
            std::vector<SpectrumPoint>& out) override;
  bool captureIQ(uint16_t samples, uint8_t rateCode,
                 std::vector<int16_t>& outIQ) override;
  bool classify(SignalClassification& out) override;
  bool transmit(const uint8_t* data, size_t len, uint32_t freqHz) override;

  bool iqDumpAvailable() const { return _iqDumpOk; }
  uint32_t iqSampleRate(uint8_t rateCode) const;

 private:
  bool _begun = false;
  bool _iqDumpOk = false;
  bool _iqDumpTried = false;
  uint32_t _freqHz = 2437000000UL;
  uint8_t _gainIndex = 0;
  bool _autoGain = true;

  bool selfTestIqDump();
  bool captureIqDump(uint16_t samples, uint8_t rateCode, std::vector<int16_t>& out);
  bool wifiSurveyScan(uint32_t fMin, uint32_t fMax, uint16_t steps,
                      std::vector<SpectrumPoint>& out);
  bool iqSpectrumScan(uint32_t fMin, uint32_t fMax, uint16_t steps,
                      std::vector<SpectrumPoint>& out);
};
