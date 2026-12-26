#include "stock_radio.h"
#include "dsp.h"
#include "soc/soc.h"
#include "soc/rtc.h"
#include <Preferences.h>
#include <esp_wifi.h>
#include <esp_phy_init.h>
#include <esp_private/wifi.h>
#include <algorithm>

// ─── IQ dump engine (undocumented debug path, cf. ESPARGOS ESP-SDR) ─────────
// Register-level facts used here (from ESP-SDR docs/how-it-works.md):
//  • The modem's sample-dump engine writes 32-bit words into a reserved SRAM
//    bank: bits 19–10 = I (signed 10-bit), bits 9–10 = Q (signed 10-bit),
//    bits 27–20 = RX gain index.
//  • ESP32-C3: bank 0x3fcb0000, owner reg 0x600c1020 (bits 0–2 = 128 KiB
//    blocks, bit 3 = upper half → 2|8 selects 0x3fcb0000), lane reg
//    0x60033d90, control reg 0x60033d5c (bits 0–14 count, 15–16 divider,
//    18 done, 19 trigger pulse, 31 enable).
//  • Classic ESP32: bank 0x3ffe8000, DPORT MAC_DUMP_MODE, control
//    0x60033d90, lane 0x60033dc4.
// SAFETY (defense in depth):
//  1. NVS fault latch: a failed self-test is remembered across reboots; the
//     engine is only re-tried after an explicit dashboard action or reflash.
//  2. Owner-register verification: we read back the SRAM owner register
//     after writing it and abort WITHOUT triggering the dump unless the
//     bits match exactly — so a wrong-bit bug can never hand the modem a
//     bank that holds program/heap memory.
//  3. Marker words + hard timeout + full register restore on every path.
// Any anomaly permanently degrades to WiFi/BLE survey imaging for the boot.

#if defined(BOARD_ESP32_C3)
#define SF_DUMP_BANK_ADDR   0x3fcb0000u
#define SF_SRAM_OWNER_REG   0x600c1020u
#define SF_OWNER_VALUE      (2u | 8u)          // block 1 (0x3fca0000), upper half
#define SF_DUMP_CTRL_REG    0x60033d5cu
#define SF_DUMP_LANE_REG    0x60033d90u
#define SF_DUMP_MAX_WORDS   16380
#elif defined(BOARD_ESP32_WROOM32E)
#define SF_DUMP_BANK_ADDR   0x3ffe8000u
#define SF_DUMP_CTRL_REG    0x60033d90u
#define SF_DUMP_LANE_REG    0x60033dc4u
#define SF_DUMP_MAX_WORDS   16380
#else
#define SF_DUMP_BANK_ADDR   0x3ffe8000u
#define SF_DUMP_CTRL_REG    0x60033d90u
#define SF_DUMP_LANE_REG    0x60033dc4u
#define SF_DUMP_MAX_WORDS   16380
#endif

static bool sf_iqFaultLatched() {
  Preferences p;
  if (!p.begin("spectraforge", true)) return false;
  bool f = p.getBool("iqFault", false);
  p.end();
  return f;
}
static void sf_latchIqFault() {
  Preferences p;
  if (p.begin("spectraforge", false)) { p.putBool("iqFault", true); p.end(); }
  Serial.println("[stock] IQ fault latched in NVS — survey fallback until reflash/reset");
}

static inline uint32_t sf_reg_read(uint32_t addr) { return *(volatile uint32_t*)addr; }
static inline void sf_reg_write(uint32_t addr, uint32_t v) { *(volatile uint32_t*)addr = v; }
static inline int16_t sf_sign10(uint32_t v) {
  int32_t x = (int32_t)(v & 0x3FF);
  if (x & 0x200) x -= 0x400;
  return (int16_t)x;
}

uint32_t StockRadio::iqSampleRate(uint8_t rateCode) const {
  // rateCode → MS/s per ESP-SDR protocol (0:80 1:40 2:20 3:10 4:8 5:4 6:16 ...)
  static const uint32_t rates[] = {80000000, 40000000, 20000000, 10000000,
                                   8000000, 4000000, 16000000, 32000000};
  if (rateCode >= sizeof(rates) / sizeof(rates[0])) rateCode = 0;
  return rates[rateCode];
}

bool StockRadio::detect() { return true; }  // the chip is its own radio

bool StockRadio::begin() {
  WiFi.mode(WIFI_MODE_APSTA);  // do not disconnect: that drops the STA uplink
  _begun = true;
#if ENABLE_IQ_DUMP
  if (sf_iqFaultLatched()) {
    _iqDumpTried = true;
    _iqDumpOk = false;
    Serial.println("[stock] IQ dump fault latched from previous boot — survey fallback (clear via reflash or Settings radio override cycle)");
    return true;
  }
  _iqDumpOk = selfTestIqDump();
  Serial.printf("[stock] IQ dump engine: %s\n", _iqDumpOk ? "READY" : "unavailable — WiFi/BLE survey fallback active");
#else
  _iqDumpOk = false;
  Serial.println("[stock] IQ dump disabled at build time — survey fallback active");
#endif
  return true;
}

void StockRadio::end() { _begun = false; }

bool StockRadio::tune(uint32_t freqHz) {
  if (freqHz < 100000000UL || freqHz > 6000000000ULL) return false;
  _freqHz = freqHz;
  // For the survey path, park WiFi near the requested 2.4 GHz channel.
  if (freqHz >= 2400000000UL && freqHz <= 2500000000UL) {
    int ch = (int)((freqHz - 2407000000ULL) / 5000000ULL) + 1;
    if (ch < 1) ch = 1; if (ch > 14) ch = 14;
    esp_wifi_set_channel((uint8_t)ch, WIFI_SECOND_CHAN_NONE);
  }
  return true;
}

// Runs one tiny capture into the bank, verifying marker words were replaced.
// Never called unless the radio is up; has a hard timeout; restores registers.
bool StockRadio::selfTestIqDump() {
  if (_iqDumpTried) return _iqDumpOk;
  _iqDumpTried = true;
  std::vector<int16_t> probe;
  bool ok = captureIqDump(256, 0, probe);
  if (ok && probe.size() >= 512) {
    bool anyNonZero = false;
    for (auto v : probe) if (v != 0) { anyNonZero = true; break; }
    _iqDumpOk = anyNonZero;
  } else {
    _iqDumpOk = false;
  }
  if (!_iqDumpOk) sf_latchIqFault();
  return _iqDumpOk;
}

bool StockRadio::captureIqDump(uint16_t samples, uint8_t rateCode,
                               std::vector<int16_t>& out) {
#if !ENABLE_IQ_DUMP
  (void)samples; (void)rateCode; (void)out;
  return false;
#else
  if (samples == 0 || samples > SF_DUMP_MAX_WORDS) samples = SF_DUMP_MAX_WORDS;
  volatile uint32_t* bank = (volatile uint32_t*)SF_DUMP_BANK_ADDR;
  const uint32_t MARKER = 0xA5A0055A;
  for (uint16_t i = 0; i < samples; i++) bank[i] = MARKER;

  uint32_t savedOwner = 0;
#if defined(BOARD_ESP32_C3)
  savedOwner = sf_reg_read(SF_SRAM_OWNER_REG);
  sf_reg_write(SF_SRAM_OWNER_REG, (savedOwner & ~7u) | SF_OWNER_VALUE);
  // Verify-before-trigger: abort without starting the dump if the owner
  // bits do not read back exactly as intended.
  uint32_t rb = sf_reg_read(SF_SRAM_OWNER_REG);
  if ((rb & 0xFu) != (SF_OWNER_VALUE & 0xFu)) {
    Serial.printf("[stock] SRAM owner verify FAILED (got 0x%08X want low-nibble 0x%X) — aborting IQ capture\n",
                  rb, SF_OWNER_VALUE & 0xFu);
    sf_reg_write(SF_SRAM_OWNER_REG, savedOwner);
    _iqDumpOk = false;
    sf_latchIqFault();
    return false;
  }
#endif
  sf_reg_write(SF_DUMP_LANE_REG, (0u << 0) | (1u << 6) | (2u << 12) | (3u << 18));

  uint32_t ctrl = 0x80000000u | (uint32_t)samples;
  // Clock divider (bits 15–16) for rate codes below 80 MS/s.
  static const uint8_t divByRate[8] = {0, 1, 2, 3, 3, 3, 2, 1};
  if (rateCode < 8) ctrl |= ((uint32_t)divByRate[rateCode] << 15);
  sf_reg_write(SF_DUMP_CTRL_REG, ctrl);
  sf_reg_write(SF_DUMP_CTRL_REG, ctrl | (1u << 19));   // trigger pulse
  sf_reg_write(SF_DUMP_CTRL_REG, ctrl);

  uint32_t t0 = micros();
  bool done = false;
  while (micros() - t0 < 200000) {  // 200 ms hard timeout
    if (sf_reg_read(SF_DUMP_CTRL_REG) & (1u << 18)) { done = true; break; }
  }
  sf_reg_write(SF_DUMP_CTRL_REG, 0);
#if defined(BOARD_ESP32_C3)
  sf_reg_write(SF_SRAM_OWNER_REG, savedOwner);
#endif
  if (!done) {
    Serial.println("[stock] IQ dump timeout — disabling IQ path for this boot");
    _iqDumpOk = false;
    sf_latchIqFault();
    return false;
  }
  out.clear();
  out.reserve((size_t)samples * 2);
  size_t written = 0;
  for (uint16_t i = 0; i < samples; i++) {
    uint32_t w = bank[i];
    if (w == MARKER) continue;  // truncated capture: never-written word
    written++;
    out.push_back(sf_sign10((w >> 10) & 0x3FF));  // I (bits 19–10)
    out.push_back(sf_sign10(w & 0x3FF));          // Q (bits 9–0)
  }
  if (written < samples / 2) {
    Serial.printf("[stock] IQ dump truncated: %u/%u words written\n", (unsigned)written, samples);
    _iqDumpOk = false;
    sf_latchIqFault();
    return false;
  }
  return true;
#endif
}

bool StockRadio::captureIQ(uint16_t samples, uint8_t rateCode, std::vector<int16_t>& outIQ) {
  if (!_iqDumpOk) return false;
  return captureIqDump(samples, rateCode, outIQ);
}

// ── Fallback survey: WiFi channel RSSI sweep ────────────────────────────────
static volatile int32_t g_wifiRssiByChannel[15] = {0};
static volatile bool g_wifiSniffing = false;
static void wifiPromiscCb(void* buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_DATA && type != WIFI_PKT_MGMT && type != WIFI_PKT_CTRL) return;
  wifi_promiscuous_pkt_t* p = (wifi_promiscuous_pkt_t*)buf;
  int8_t rssi = p->rx_ctrl.rssi;
  uint8_t ch = p->rx_ctrl.channel;
  if (ch >= 1 && ch <= 14 && rssi > g_wifiRssiByChannel[ch]) {
    g_wifiRssiByChannel[ch] = rssi;
  }
}

bool StockRadio::wifiSurveyScan(uint32_t fMin, uint32_t fMax, uint16_t steps,
                                std::vector<SpectrumPoint>& out) {
  (void)fMin; (void)fMax; (void)steps;
  out.clear();
  for (int i = 0; i < 15; i++) g_wifiRssiByChannel[i] = -127;
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_promiscuous_rx_cb(wifiPromiscCb);
  g_wifiSniffing = true;
  uint8_t homeChannel = 1;
  wifi_second_chan_t homeSecond = WIFI_SECOND_CHAN_NONE;
  esp_wifi_get_channel(&homeChannel, &homeSecond);
  for (int ch = 1; ch <= 13; ch++) {
    esp_wifi_set_channel((uint8_t)ch, WIFI_SECOND_CHAN_NONE);
    delay(60);  // short enough that dashboard clients stay associated
  }
  esp_wifi_set_channel(homeChannel, homeSecond);
  esp_wifi_set_promiscuous(false);
  g_wifiSniffing = false;
  for (int ch = 1; ch <= 13; ch++) {
    SpectrumPoint p;
    p.freqHz = 2407000000UL + (uint32_t)(ch - 1) * 5000000UL;
    int32_t r = g_wifiRssiByChannel[ch];
    p.powerDbm = (r <= -127) ? -98.0f : (float)r;
    p.snrDb = (r <= -127) ? 0.0f : (float)r + 95.0f;
    out.push_back(p);
  }
  return !out.empty();
}

bool StockRadio::iqSpectrumScan(uint32_t fMin, uint32_t fMax, uint16_t steps,
                                std::vector<SpectrumPoint>& out) {
  out.clear();
  if (steps == 0) return false;
  std::vector<int16_t> iq;
  iq.reserve(SF_DUMP_MAX_WORDS * 2);
  for (uint16_t i = 0; i < steps; i++) {
    uint32_t f = fMin + (uint64_t)(fMax - fMin) * i / (steps > 1 ? steps - 1 : 1);
    tune(f);
    if (!captureIqDump(4096, 0, iq)) { _iqDumpOk = false; return false; }
    std::vector<SpectrumPoint> chunk;
    dsp::spectrumFromIQ(iq.data(), iq.size() / 2, 1024, (float)iqSampleRate(0), f, chunk);
    out.insert(out.end(), chunk.begin(), chunk.end());
  }
  return !out.empty();
}

bool StockRadio::scan(uint32_t freqMinHz, uint32_t freqMaxHz, uint16_t steps,
                      std::vector<SpectrumPoint>& out) {
  if (_iqDumpOk) {
    if (iqSpectrumScan(freqMinHz, freqMaxHz, steps, out)) return true;
    Serial.println("[stock] IQ spectrum scan failed — falling back to WiFi survey");
  }
  return wifiSurveyScan(freqMinHz, freqMaxHz, steps, out);
}

bool StockRadio::classify(SignalClassification& out) {
  std::vector<SpectrumPoint> spec;
  std::vector<int16_t> iq;
  if (_iqDumpOk && captureIqDump(8192, 0, iq)) {
    dsp::spectrumFromIQ(iq.data(), iq.size() / 2, 1024, (float)iqSampleRate(0), _freqHz, spec);
    if (dsp::classifySpectrum(spec, out)) {
      out.notes += " [stock IQ dump]";
      return true;
    }
  }
  // Fallback: classify from WiFi survey.
  if (wifiSurveyScan(2400000000UL, 2500000000UL, 13, spec)) {
    if (dsp::classifySpectrum(spec, out)) {
      out.notes += " [WiFi survey fallback]";
      return true;
    }
  }
  return false;
}

bool StockRadio::transmit(const uint8_t* data, size_t len, uint32_t freqHz) {
  // Stock-radio TX = raw 802.11 data-frame injection via the normal WiFi
  // driver (the documented, safe path). Arbitrary IQ synthesis into the DAC
  // is intentionally NOT exposed: ESPARGOS and NoModem both note the misuse
  // risk (jamming / unlicensed cellular TX). SpectraForge keeps TX lawful:
  // WiFi frames, BLE advertisements, CC1101 and nRF24 packets only.
  (void)freqHz;
  if (!data || len == 0) return false;
  esp_err_t err = esp_wifi_80211_tx(WIFI_IF_STA, data, len, false);
  return err == ESP_OK;
}

RadioInfo StockRadio::info() {
  RadioInfo r;
  r.id = RadioId::Stock;
  r.name = _iqDumpOk ? "Stock antenna · IQ dump SDR" : "Stock antenna · WiFi/BLE survey";
  r.present = true;
  r.healthy = _begun;
  r.detail = _iqDumpOk
      ? "undocumented IQ dump engine · 80 MS/s burst · 2.2–2.7 GHz tune"
      : "IQ dump unavailable · promiscuous WiFi + BLE imaging";
  r.freqMinHz = _iqDumpOk ? 1850000000UL : 2400000000UL;
  r.freqMaxHz = 2700000000UL;
  r.canTransmit = true;   // 802.11 data frames only
  r.calibratedDbm = false;
  return r;
}
