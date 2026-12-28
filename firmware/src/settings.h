#pragma once
#include "spectraforge_config.h"
#include <Arduino.h>
#include <Preferences.h>

// Persisted configuration (NVS namespace "spectraforge").
// Managed from the dashboard Settings panel; every field has a safe default
// and the store self-heals (corrupt NVS → defaults + safe-mode AP).
class Settings {
 public:
  static Settings& instance() {
    static Settings s;
    return s;
  }
  // Public constructor: main() owns one static instance (the singleton
  // above is kept for convenience accessors used across modules).
  Settings() = default;
  void load();
  void save();

  // WiFi AP (dashboard access point)
  String apSsid() const { return _apSsid; }
  String apPass() const { return _apPass; }
  void setAp(const String& ssid, const String& pass) { _apSsid = ssid; _apPass = pass; }

  // Optional STA uplink (for AI API calls / OTA). Empty = AP-only.
  String staSsid() const { return _staSsid; }
  String staPass() const { return _staPass; }
  void setSta(const String& ssid, const String& pass) { _staSsid = ssid; _staPass = pass; }

  // Radio detection overrides: 0=auto, 1=force present, 2=force absent
  uint8_t cc1101Mode() const { return _cc1101Mode; }
  uint8_t nrf24Mode() const { return _nrf24Mode; }
  void setRadioModes(uint8_t cc, uint8_t nrf) { _cc1101Mode = cc; _nrf24Mode = nrf; }

  // AI agent (OpenAI/OpenRouter-compatible). API key stored in NVS only;
  // the dashboard masks it and it is never echoed back in full.
  String aiBaseUrl() const { return _aiBaseUrl; }
  String aiApiKey() const { return _aiApiKey; }
  String aiModel() const { return _aiModel; }
  bool aiEnabled() const { return _aiEnabled; }
  void setAi(const String& base, const String& key, const String& model, bool enabled) {
    _aiBaseUrl = base; _aiApiKey = key; _aiModel = model; _aiEnabled = enabled;
  }

  // Behaviour
  bool watchdogEnabled() const { return _watchdog; }
  void setWatchdog(bool v) { _watchdog = v; }
  bool telemetryEnabled() const { return _telemetry; }
  void setTelemetry(bool v) { _telemetry = v; }

 private:
  String _apSsid = SF_DEFAULT_AP_SSID;
  String _apPass = SF_DEFAULT_AP_PASS;
  String _staSsid, _staPass;
  uint8_t _cc1101Mode = 0, _nrf24Mode = 0;
  String _aiBaseUrl = "https://openrouter.ai/api/v1";
  String _aiApiKey;
  String _aiModel = "openai/gpt-4o-mini";
  bool _aiEnabled = false;
  bool _watchdog = true;
  bool _telemetry = true;
};
