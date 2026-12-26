#include "settings.h"
#include "spectraforge_config.h"

void Settings::load() {
  Preferences p;
  if (!p.begin("spectraforge", true)) return;  // read-only open fails → defaults
  _apSsid = p.getString("apSsid", _apSsid);
  _apPass = p.getString("apPass", _apPass);
  _staSsid = p.getString("staSsid", _staSsid);
  _staPass = p.getString("staPass", _staPass);
  _cc1101Mode = p.getUChar("ccMode", 0);
  _nrf24Mode = p.getUChar("nrfMode", 0);
  _aiBaseUrl = p.getString("aiBase", _aiBaseUrl);
  _aiApiKey = p.getString("aiKey", _aiApiKey);
  _aiModel = p.getString("aiModel", _aiModel);
  _aiEnabled = p.getBool("aiEn", false);
  _watchdog = p.getBool("wdEn", true);
  _telemetry = p.getBool("tlmEn", true);
  p.end();
  if (_apPass.length() < 8) _apPass = SF_DEFAULT_AP_PASS;  // WPA2 minimum
  Serial.println("[settings] loaded from NVS");
}

void Settings::save() {
  Preferences p;
  if (!p.begin("spectraforge", false)) {
    Serial.println("[settings] NVS write failed — continuing with RAM copy");
    return;
  }
  p.putString("apSsid", _apSsid);
  p.putString("apPass", _apPass);
  p.putString("staSsid", _staSsid);
  p.putString("staPass", _staPass);
  p.putUChar("ccMode", _cc1101Mode);
  p.putUChar("nrfMode", _nrf24Mode);
  p.putString("aiBase", _aiBaseUrl);
  p.putString("aiKey", _aiApiKey);
  p.putString("aiModel", _aiModel);
  p.putBool("aiEn", _aiEnabled);
  p.putBool("wdEn", _watchdog);
  p.putBool("tlmEn", _telemetry);
  p.end();
  Serial.println("[settings] saved to NVS");
}
