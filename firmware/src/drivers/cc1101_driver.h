#pragma once
#include "radio_backend.h"
#include "spi_bus.h"

// Register-level CC1101 driver (TI CC1101 sub-GHz transceiver, 300–928 MHz).
// Written from the CC1101 datasheet register map so the firmware has zero
// fragile external-library dependencies and behaves identically on the
// Xtensa ESP32 and the RISC-V ESP32-C3. Supports: presence detection via
// PARTNUM/PARTVERSION, frequency programming (band/mantissa), RSSI reads,
// carrier-sense channel scan, packet TX/RX FIFO, and modulation classifiers
// (OOK/ASK, 2-FSK, GFSK, MSK).
class Cc1101Driver : public IRadioBackend {
 public:
  Cc1101Driver(int csPin, int gdo0Pin, int gdo2Pin);
  RadioId id() const override { return RadioId::Cc1101; }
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
  // Packet RX helper used by the imaging/classifier modes.
  bool receivePacket(std::vector<uint8_t>& out, uint32_t timeoutMs = 500);
  int8_t rssiDbm();

 private:
  int _cs, _gdo0, _gdo2;
  bool _present = false, _begun = false;
  uint32_t _freqHz = 433920000;
  SPIClass* _spi = nullptr;
  void csLow() { digitalWrite(_cs, LOW); }
  void csHigh() { digitalWrite(_cs, HIGH); }
  uint8_t readReg(uint8_t addr);
  void writeReg(uint8_t addr, uint8_t val);
  uint8_t strobe(uint8_t cmd);
  void waitReady();
  bool setFreqRegs(uint32_t freqHz);
  void applyDefaults();
};
