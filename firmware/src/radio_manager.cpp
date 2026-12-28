#include "radio_manager.h"
#include "drivers/stock_radio.h"
#include "drivers/cc1101_driver.h"
#include "drivers/nrf24_driver.h"
#include "settings.h"
#include "drivers/spi_bus.h"
#include <ArduinoJson.h>

#ifndef CC1101_CS_PIN
#define CC1101_CS_PIN 5
#endif
#ifndef CC1101_GDO0_PIN
#define CC1101_GDO0_PIN 17
#endif
#ifndef CC1101_GDO2_PIN
#define CC1101_GDO2_PIN 16
#endif
#ifndef NRF24_CS_PIN
#define NRF24_CS_PIN 5
#endif
#ifndef NRF24_CE_PIN
#define NRF24_CE_PIN 4
#endif

void RadioManager::init() {
  _stock.reset(new StockRadio());
  _cc1101.reset(new Cc1101Driver(CC1101_CS_PIN, CC1101_GDO0_PIN, CC1101_GDO2_PIN));
  _nrf24.reset(new Nrf24Driver(NRF24_CS_PIN, NRF24_CE_PIN));
  _stock->detect();
  _stock->begin();

  // Deselect both modules before any traffic so neither drives MISO while the
  // other is probed, then start the bus on the wiring-guide pins. Later
  // begin() calls inside the drivers are no-ops.
  pinMode(CC1101_CS_PIN, OUTPUT); digitalWrite(CC1101_CS_PIN, HIGH);
  pinMode(NRF24_CS_PIN, OUTPUT);  digitalWrite(NRF24_CS_PIN, HIGH);
  sharedSpi().begin(SF_SPI_SCK, SF_SPI_MISO, SF_SPI_MOSI, -1);

  // Shared SPI bus: detect sequentially, respecting dashboard overrides.
  // "force absent" skips probing entirely (wiring conflicts, bench testing).
  Settings& s = Settings::instance();
  if (s.cc1101Mode() != 2) {  // 0=auto 1=force present 2=force absent
    bool found = _cc1101->detect();
    if (found || s.cc1101Mode() == 1) _cc1101->begin();
  }
  if (s.nrf24Mode() != 2) {
    bool found = _nrf24->detect();
    if (found || s.nrf24Mode() == 1) _nrf24->begin();
  }
  _inited = true;
  Serial.printf("[radios] stock=up cc1101=%s nrf24=%s\n",
                _cc1101->info().present ? "present" : "absent",
                _nrf24->info().present ? "present" : "absent");
}

void RadioManager::redetect() {
  Settings& s = Settings::instance();
  if (s.cc1101Mode() != 2 && _cc1101->detect()) _cc1101->begin();
  if (s.nrf24Mode() != 2 && _nrf24->detect()) _nrf24->begin();
}

IRadioBackend* RadioManager::backend(RadioId id) {
  switch (id) {
    case RadioId::Stock: return _stock.get();
    case RadioId::Cc1101: return _cc1101.get();
    case RadioId::Nrf24: return _nrf24.get();
    default: return nullptr;
  }
}

IRadioBackend* RadioManager::bestForBand(uint32_t freqHz) {
  // Sub-GHz → CC1101; 2.4 GHz → prefer nRF24 for packet work but stock for
  // spectrum; always fall back to any healthy backend (failover).
  IRadioBackend* order[3];
  if (freqHz < 1000000000UL) {
    order[0] = _cc1101.get(); order[1] = _stock.get(); order[2] = _nrf24.get();
  } else {
    order[0] = _stock.get(); order[1] = _nrf24.get(); order[2] = _cc1101.get();
  }
  for (auto* b : order) if (b && b->healthy()) return b;
  return _stock.get();
}

std::vector<RadioInfo> RadioManager::radios() {
  std::vector<RadioInfo> v;
  if (_stock) v.push_back(_stock->info());
  if (_cc1101) v.push_back(_cc1101->info());
  if (_nrf24) v.push_back(_nrf24->info());
  return v;
}

// A radio may only stand in for another if it actually covers the request;
// otherwise the dashboard would show 2.4 GHz data labelled as sub-GHz.
static bool covers(IRadioBackend* b, uint32_t fMin, uint32_t fMax) {
  if (!b || !b->healthy()) return false;
  RadioInfo i = b->info();
  return fMin <= i.freqMaxHz && fMax >= i.freqMinHz;
}

bool RadioManager::scan(RadioId id, uint32_t fMin, uint32_t fMax, uint16_t steps,
                        std::vector<SpectrumPoint>& out, IRadioBackend** used) {
  IRadioBackend* b = backend(id);
  if (!covers(b, fMin, fMax)) {
    b = bestForBand(fMin);
    if (!covers(b, fMin, fMax)) return false;
  }
  if (used) *used = b;
  return b->scan(fMin, fMax, steps, out);
}

bool RadioManager::classify(RadioId id, SignalClassification& out) {
  IRadioBackend* b = backend(id);
  return b && b->healthy() && b->classify(out);
}

bool RadioManager::transmit(RadioId id, const uint8_t* data, size_t len, uint32_t freqHz) {
  // Never fail over on transmit: sending on a different radio is not a success.
  IRadioBackend* b = backend(id);
  return b && b->healthy() && b->info().canTransmit && b->transmit(data, len, freqHz);
}

String RadioManager::summaryJson() {
  JsonDocument doc;
  JsonArray arr = doc["radios"].to<JsonArray>();
  for (auto& r : radios()) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = (int)r.id;
    o["name"] = r.name;
    o["present"] = r.present;
    o["healthy"] = r.healthy;
    o["detail"] = r.detail;
    o["freqMinMHz"] = r.freqMinHz / 1e6f;
    o["freqMaxMHz"] = r.freqMaxHz / 1e6f;
    o["canTransmit"] = r.canTransmit;
    o["calibratedDbm"] = r.calibratedDbm;
  }
  String s;
  serializeJson(doc, s);
  return s;
}
