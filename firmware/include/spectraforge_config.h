#pragma once
#include <Arduino.h>

// ─── SpectraForge configuration ─────────────────────────────────────────────
// Targets: ESP32-WROOM-32E (classic ESP32) & ESP32-C3 (RISC-V)
// Radios:  stock 2.4 GHz (IQ dump + WiFi/BLE) · CC1101 sub-GHz · nRF24L01+ 2.4 GHz

#define SF_VERSION        "1.0.1"
#define SF_CODENAME       "SpectraForge"
#define SF_DEFAULT_AP_SSID "SpectraForge"
#define SF_DEFAULT_AP_PASS "spectraforge"

// Stock-radio IQ dump engine (undocumented debug path, cf. ESP-SDR / ESPARGOS).
// Enabled by default but runtime self-tested: any failure permanently falls
// back to WiFi-promiscuous + BLE imaging on that boot (see StockRadio).
// OFF by default: the capture bank is not reserved from the heap, so a dump can
// overwrite live memory. Opt in with -DENABLE_IQ_DUMP=1 for bench work only.
#ifndef ENABLE_IQ_DUMP
#define ENABLE_IQ_DUMP 0
#endif

// Auto-detect both external radios on every boot; user can override in the
// dashboard settings panel (persisted to NVS).
#define SF_AUTODETECT_RADIO 1

// AI agent (OpenAI / OpenRouter compatible chat-completions + tool calling)
#define SF_AI_MAX_TOOL_ROUNDS 5
#define SF_AI_TIMEOUT_MS      30000

// Redundancy
#define SF_WATCHDOG_TIMEOUT_S 10
#define SF_SAFE_MODE_PIN      -1   // set to a GPIO to force safe-mode AP on boot

#if defined(BOARD_ESP32_WROOM32E)
  #define SF_CHIP_NAME "ESP32-WROOM-32E"
  #define SF_IQ_MAX_SAMPLES 16380
#elif defined(BOARD_ESP32_C3)
  #define SF_CHIP_NAME "ESP32-C3"
  #define SF_IQ_MAX_SAMPLES 16380
#else
  #define SF_CHIP_NAME "ESP32"
  #define SF_IQ_MAX_SAMPLES 16380
#endif

// FFT sizes offered by the on-chip spectrum engine
#define SF_FFT_MIN 256
#define SF_FFT_MAX 2048

enum class RadioId : uint8_t { Stock = 0, Cc1101 = 1, Nrf24 = 2, None = 3 };
enum class ImagingMode : uint8_t {
  Spectrum = 0,        // FFT magnitude (stock IQ) / RSSI sweep (CC1101/nRF24)
  Waterfall = 1,       // time × frequency
  ChannelHeatmap = 2,  // 2.4 GHz channel occupancy
  SubGhzSurvey = 3,    // CC1101 300–928 MHz occupancy
  FusionPanorama = 4,  // merged multi-radio occupancy 300 MHz – 2.7 GHz
  Classifier = 5,      // modulation / protocol fingerprinting
  RssiRanging = 6      // RSSI-based distance estimation demo
};
