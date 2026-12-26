#pragma once
#include "radio_backend.h"
#include "spi_bus.h"

// Register-level nRF24L01+ driver (2.4 GHz, 126 channels, 250 kbps–2 Mbps).
// Auto-detection: reads CONFIG/FIFO_STATUS/STATUS and writes a known
// TX_ADDR pattern back — a module that echoes the pattern is present.
// Features: channel energy scan (RPD/CD register), RSSI-via-carrier-detect
// survey, packet TX/RX with auto-ACK, and protocol fingerprinting
// (ESB / ShockBurst-like / plain carrier).
class Nrf24Driver : public IRadioBackend {
 public:
  Nrf24Driver(int csPin, int cePin);
  RadioId id() const override { return RadioId::Nrf24; }
  RadioInfo info() override;
  bool detect() override;
  bool begin() override;
  void end() override;
  bool healthy() override { return _present && _begun; }
  bool tune(uint32_t freqHz) override;
  uint32_t frequency() const override { return _freqHz; }
  bool scan(uint32_t freqMinHz, uint32_t freqMaxHz, uint16_t steps,
            std::vector<SpectrumPoint>& out) override;
  bool classify(SignalClassification& out) override;
  bool transmit(const uint8_t* data, size_t len, uint32_t freqHz) override;
  bool receivePacket(std::vector<uint8_t>& out, uint32_t timeoutMs = 300);

 private:
  int _cs, _ce;
  bool _present = false, _begun = false;
  uint32_t _freqHz = 2432000000UL;
  uint8_t _channel = 76;
  SPIClass* _spi = nullptr;
  uint8_t rd(uint8_t reg);
  void wr(uint8_t reg, uint8_t val);
  void wrBuf(uint8_t reg, const uint8_t* buf, size_t len);
  void rdBuf(uint8_t reg, uint8_t* buf, size_t len);
  uint8_t cmd(uint8_t c);
  static uint8_t freqToChannel(uint32_t hz) {
    // channels: 2400 + ch MHz, ch 0..125
    int64_t ch = (int64_t)((hz - 2400000000ULL) / 1000000ULL);
    if (ch < 0) ch = 0; if (ch > 125) ch = 125;
    return (uint8_t)ch;
  }
};
