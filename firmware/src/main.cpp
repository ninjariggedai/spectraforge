#include <Arduino.h>
#include <WiFi.h>
#include <esp_task_wdt.h>
#include "spectraforge_config.h"
#include "settings.h"
#include "radio_manager.h"
#include "web_server.h"
#include "ai_agent.h"

RadioManager g_radios;
AiAgent g_ai;
static WebServer g_web;
static Settings* g_settings = nullptr;

// ── Redundancy: hardware watchdog + safe-mode AP ────────────────────────────
// If the firmware wedges (radio driver hang, IQ dump fault), the task
// watchdog resets the chip; the dual OTA partition then either boots the
// previous good image or the dashboard still comes up in safe mode with
// the stock survey radio. A boot-loop counter in NVS forces safe mode
// after 3 consecutive watchdog resets so the user can always recover.

static void feedWatchdog() { esp_task_wdt_reset(); }

static void initWatchdog(bool enabled) {
  if (!enabled) return;
  // Arduino-ESP32 (IDF 5.x) classic API: esp_task_wdt_init(timeout_s, panic).
  if (esp_task_wdt_init(SF_WATCHDOG_TIMEOUT_S, true) == ESP_OK) {
    esp_task_wdt_add(nullptr);
    Serial.println("[watchdog] supervisor armed");
  }
}

static bool bootCountExceeded() {
  Preferences p;
  if (!p.begin("spectraforge", false)) return false;
  uint8_t n = p.getUChar("bootFails", 0) + 1;
  p.putUChar("bootFails", n);
  p.end();
  Serial.printf("[boot] consecutive boot counter: %u\n", n);
  return n >= 3;
}
static void clearBootCounter() {
  Preferences p;
  if (p.begin("spectraforge", false)) { p.putUChar("bootFails", 0); p.end(); }
}

static void startWiFi(bool safeMode) {
  Settings& s = Settings::instance();
  WiFi.mode(WIFI_MODE_APSTA);
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1),
                    IPAddress(255, 255, 255, 0));
  String ssid = safeMode ? (s.apSsid() + "-RECOVERY") : s.apSsid();
  WiFi.softAP(ssid.c_str(), s.apPass().c_str());
  Serial.printf("[wifi] AP '%s' up at http://192.168.4.1/\n", ssid.c_str());

  if (!safeMode && s.staSsid().length() > 0) {
    WiFi.begin(s.staSsid().c_str(), s.staPass().c_str());
    uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < 8000) delay(250);
    if (WiFi.status() == WL_CONNECTED) {
      Serial.printf("[wifi] STA uplink %s (AI/OTA available)\n", WiFi.localIP().toString().c_str());
    } else {
      Serial.println("[wifi] STA uplink unavailable — AP-only mode (AI agent offline, heuristics active)");
    }
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.printf("\n=== %s v%s (%s) ===\n", SF_CODENAME, SF_VERSION, SF_CHIP_NAME);

  static Settings settings;
  g_settings = &settings;
  settings.load();

  bool safeMode = bootCountExceeded();
  if (safeMode) {
    Serial.println("[boot] SAFE MODE: repeated resets detected — dashboard + stock survey only");
  }
  initWatchdog(settings.watchdogEnabled());

  startWiFi(safeMode);

  // Radios: auto-detect CC1101/nRF24, self-test the stock IQ dump engine.
  // In safe mode we still bring up the stock radio (survey path is safe).
  g_radios.init();
  clearBootCounter();

  g_web.begin();
  feedWatchdog();
  Serial.println("[main] SpectraForge ready — open the dashboard and scan!");
}

void loop() {
  g_web.loop();
  feedWatchdog();
  delay(10);
}
