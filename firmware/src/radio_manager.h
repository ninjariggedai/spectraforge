#pragma once
#include "radio_backend.h"
#include <memory>
#include <vector>

// Owns all three radio backends. Responsibilities:
//  • auto-detect CC1101 + nRF24 on the shared SPI bus (with a per-radio
//    "force present/absent/auto" override persisted in NVS by Settings)
//  • pick the best healthy backend for a requested band, with failover
//  • expose a single scan/classify/transmit surface to the web API and the
//    AI agent tool layer
class RadioManager {
 public:
  void init();
  std::vector<RadioInfo> radios();
  IRadioBackend* backend(RadioId id);
  IRadioBackend* bestForBand(uint32_t freqHz);
  bool scan(RadioId id, uint32_t fMin, uint32_t fMax, uint16_t steps,
            std::vector<SpectrumPoint>& out, IRadioBackend** used = nullptr);
  bool classify(RadioId id, SignalClassification& out);
  bool transmit(RadioId id, const uint8_t* data, size_t len, uint32_t freqHz);
  // Force-refresh detection (dashboard "Re-detect radios" button).
  void redetect();
  String summaryJson();

 private:
  std::unique_ptr<IRadioBackend> _stock;
  std::unique_ptr<IRadioBackend> _cc1101;
  std::unique_ptr<IRadioBackend> _nrf24;
  bool _inited = false;
};
