#include "web_server.h"
#include <WiFi.h>
#include "settings.h"
#include "radio_manager.h"
#include "ai_agent.h"
#include "dsp.h"
#include <SPIFFS.h>
#include <ArduinoJson.h>
#include <Update.h>
#include <esp_ota_ops.h>

extern RadioManager g_radios;
extern AiAgent g_ai;
static WebServer* g_serverPtr = nullptr;

static String spectrumJson(const std::vector<SpectrumPoint>& pts, bool calibrated, const String& radioName) {
  JsonDocument d;
  d["type"] = "spectrum";
  d["radio"] = radioName;
  d["calibrated"] = calibrated;
  JsonArray a = d["points"].to<JsonArray>();
  for (auto& p : pts) {
    JsonObject o = a.add<JsonObject>();
    o["mhz"] = p.freqHz / 1e6f;
    o["dbm"] = p.powerDbm;
    o["snr"] = p.snrDb;
  }
  String s; serializeJson(d, s); return s;
}

// CORS + Private-Network-Access headers so the standalone installable PWA
// (served from http://localhost or another local origin) can call this
// board's API and WebSocket. Chrome requires an OPTIONS preflight answer
// and Access-Control-Allow-Private-Network for public→private requests;
// localhost→private needs the CORS grant. Harmless for same-origin use.
static void addCorsHeaders(AsyncWebServerRequest* req, AsyncWebServerResponse* res) {
  String origin = "*";
  if (req->hasHeader("Origin")) {
    const AsyncWebHeader* h = req->getHeader("Origin");
    if (h) origin = h->value();
  }
  res->addHeader("Access-Control-Allow-Origin", origin.c_str());
  res->addHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  res->addHeader("Access-Control-Allow-Headers", "Content-Type");
  res->addHeader("Access-Control-Allow-Private-Network", "true");
  res->addHeader("Vary", "Origin");
}

static void sendJson(AsyncWebServerRequest* req, int code, const String& json) {
  AsyncWebServerResponse* res = req->beginResponse(code, "application/json", json);
  addCorsHeaders(req, res);
  req->send(res);
}

// Correct Content-Type per extension is essential: browsers refuse to
// execute JS / apply CSS served as application/octet-stream, which left
// the dashboard blank. Service workers also require a JS MIME type and
// (on HTTPS/localhost) a secure context.
static const char* mimeForPath(const String& p) {
  if (p.endsWith(".html") || p.endsWith(".htm")) return "text/html";
  if (p.endsWith(".js")) return "application/javascript";
  if (p.endsWith(".css")) return "text/css";
  if (p.endsWith(".json") || p.endsWith(".webmanifest")) return "application/manifest+json";
  if (p.endsWith(".png")) return "image/png";
  if (p.endsWith(".svg")) return "image/svg+xml";
  if (p.endsWith(".ico")) return "image/x-icon";
  return "application/octet-stream";
}

void WebServer::begin() {
  g_serverPtr = this;
  SPIFFS.begin(true);

  // Answer CORS preflights for the standalone PWA (localhost → board).
  _server.onNotFound([](AsyncWebServerRequest* req) {
    if (req->method() == HTTP_OPTIONS) {
      AsyncWebServerResponse* res = req->beginResponse(204);
      addCorsHeaders(req, res);
      req->send(res);
      return;
    }
    String path = req->url();
    if (path == "/") path = "/index.html";
    // Never SPA-fallback API misses to HTML — return a real 404 instead.
    if (path.startsWith("/api/")) {
      AsyncWebServerResponse* res = req->beginResponse(404, "application/json", "{\"error\":\"not found\"}");
      addCorsHeaders(req, res);
      req->send(res);
      return;
    }
    String file = "/webapp" + path;
    if (SPIFFS.exists(file)) {
      AsyncWebServerResponse* res = req->beginResponse(SPIFFS, file, mimeForPath(file));
      addCorsHeaders(req, res);
      req->send(res);
    } else if (SPIFFS.exists("/webapp/index.html")) {
      AsyncWebServerResponse* res = req->beginResponse(SPIFFS, "/webapp/index.html", "text/html");
      addCorsHeaders(req, res);
      req->send(res);
    } else {
      AsyncWebServerResponse* res = req->beginResponse(404, "text/plain", "SpectraForge webapp not found (upload SPIFFS image)");
      addCorsHeaders(req, res);
      req->send(res);
    }
  });

  _ws.onEvent([](AsyncWebSocket* server, AsyncWebSocketClient* client,
                 AwsEventType type, void* arg, uint8_t* data, size_t len) {
    (void)server; (void)client; (void)arg; (void)data; (void)len;
    if (type == WS_EVT_CONNECT) Serial.printf("[ws] client %u connected\n", client->id());
  });
  _server.addHandler(&_ws);

  // ── Info ──
  _server.on("/api/info", HTTP_GET, [](AsyncWebServerRequest* req) {
    JsonDocument d;
    d["name"] = SF_CODENAME;
    d["version"] = SF_VERSION;
    d["chip"] = SF_CHIP_NAME;
    d["ip"] = WiFi.localIP().toString();
    d["mac"] = WiFi.macAddress();
    d["freeHeap"] = ESP.getFreeHeap();
    d["uptimeSec"] = millis() / 1000;
    d["flashMB"] = ESP.getFlashChipSize() / (1024 * 1024);
    String s; serializeJson(d, s);
    sendJson(req, 200, s);
  });

  // ── Radios ──
  _server.on("/api/radios", HTTP_GET, [](AsyncWebServerRequest* req) {
    sendJson(req, 200, g_radios.summaryJson());
  });
  _server.on("/api/radios/redetect", HTTP_POST, [](AsyncWebServerRequest* req) {
    g_radios.redetect();
    sendJson(req, 200, g_radios.summaryJson());
  });

  // ── Scan ──
  _server.on("/api/scan", HTTP_POST, [](AsyncWebServerRequest* req) {
    JsonDocument body;
    String payload;
    if (req->hasParam("body", true)) payload = req->getParam("body", true)->value();
    if (payload.isEmpty() || deserializeJson(body, payload)) {
      sendJson(req, 400, "{\"ok\":false,\"error\":\"invalid JSON\"}");
      return;
    }
    RadioId id = (RadioId)(int)(body["radio"] | 0);
    uint32_t fMin = (uint32_t)((body["fMinMHz"] | 2400.0f) * 1e6f);
    uint32_t fMax = (uint32_t)((body["fMaxMHz"] | 2500.0f) * 1e6f);
    uint16_t steps = (uint16_t)(body["steps"] | 96);
    if (steps > 256) steps = 256;
    if (fMax <= fMin) { sendJson(req, 400, "{\"ok\":false,\"error\":\"fMax must exceed fMin\"}"); return; }
    std::vector<SpectrumPoint> spec;
    bool ok = g_radios.scan(id, fMin, fMax, steps, spec);
    if (!ok) { sendJson(req, 200, "{\"ok\":false,\"error\":\"scan failed on all radios\"}"); return; }
    bool calib = false;
    IRadioBackend* b = g_radios.backend(id);
    if (b) calib = b->info().calibratedDbm;
    sendJson(req, 200, spectrumJson(spec, calib, b ? b->info().name : "auto"));
  });

  // ── Classify ──
  _server.on("/api/classify", HTTP_POST, [](AsyncWebServerRequest* req) {
    JsonDocument body; String payload;
    if (req->hasParam("body", true)) payload = req->getParam("body", true)->value();
    if (!payload.isEmpty()) deserializeJson(body, payload);
    RadioId id = (RadioId)(int)(body["radio"] | 0);
    SignalClassification c;
    bool ok = g_radios.classify(id, c);
    JsonDocument d;
    d["ok"] = ok;
    if (ok) {
      d["protocol"] = c.protocol; d["confidence"] = c.confidence;
      d["centerMHz"] = c.centerFreqMHz; d["bandwidthKHz"] = c.bandwidthKHz;
      d["snrDb"] = c.snrDb; d["notes"] = c.notes;
    } else d["error"] = "classification failed";
    String s; serializeJson(d, s);
    sendJson(req, 200, s);
  });

  // ── Transmit test ──
  _server.on("/api/transmit", HTTP_POST, [](AsyncWebServerRequest* req) {
    JsonDocument body; String payload;
    if (req->hasParam("body", true)) payload = req->getParam("body", true)->value();
    if (payload.isEmpty() || deserializeJson(body, payload)) {
      sendJson(req, 400, "{\"ok\":false,\"error\":\"invalid JSON\"}"); return;
    }
    RadioId id = (RadioId)(int)(body["radio"] | 0);
    uint32_t freq = (uint32_t)((body["freqMHz"] | 433.92f) * 1e6f);
    String text = body["payload"] | "SPECTRAFORGE-TEST";
    bool ok = g_radios.transmit(id, (const uint8_t*)text.c_str(), text.length(), freq);
    sendJson(req, 200, ok ? "{\"ok\":true}" : "{\"ok\":false,\"error\":\"transmit failed\"}");
  });

  // ── Imaging modes ──
  auto imagingHandler = [](const char* mode) {
    return [mode](AsyncWebServerRequest* req) {
      std::vector<SpectrumPoint> spec;
      String summary;
      bool ok = false;
      bool calib = false;
      if (strcmp(mode, "channel-heatmap") == 0) {
        ok = g_radios.scan(RadioId::Stock, 2400000000UL, 2500000000UL, 26, spec);
        summary = ok ? "WiFi channel survey (stock antenna promiscuous RSSI)." : "Stock survey failed.";
      } else if (strcmp(mode, "subghz-survey") == 0) {
        ok = g_radios.scan(RadioId::Cc1101, 300000000UL, 928000000UL, 128, spec);
        calib = true;
        summary = ok ? "CC1101 RSSI sweep 300–928 MHz (calibrated dBm)." : "CC1101 absent — connect the module and re-detect.";
      } else if (strcmp(mode, "fusion") == 0) {
        std::vector<SpectrumPoint> sub, ism;
        bool a = g_radios.scan(RadioId::Cc1101, 300000000UL, 928000000UL, 96, sub);
        bool b2 = g_radios.scan(RadioId::Stock, 2400000000UL, 2500000000UL, 96, ism);
        spec = sub;
        spec.insert(spec.end(), ism.begin(), ism.end());
        ok = a || b2;
        summary = "Fusion panorama: " + String(a ? "CC1101 " : "") + String(b2 ? "stock 2.4 GHz" : "") + " merged (levels per-radio calibrated/relative).";
      } else if (strcmp(mode, "rssi-ranging") == 0) {
        ok = g_radios.scan(RadioId::Cc1101, 433000000UL, 434800000UL, 24, spec);
        calib = true;
        if (ok && !spec.empty()) {
          float peak = -1e9f; uint32_t pf = 0;
          for (auto& p : spec) if (p.powerDbm > peak) { peak = p.powerDbm; pf = p.freqHz; }
          float dist = dsp::rssiToDistanceM(peak, 0.0f, 2.2f);
          char buf[160];
          snprintf(buf, sizeof(buf),
                   "Strongest 433 MHz emitter: %.2f MHz @ %.1f dBm → est. distance %.1f m (log-distance, n=2.2, Tx 0 dBm).",
                   pf / 1e6f, peak, dist);
          summary = buf;
        } else summary = "CC1101 absent — connect the module and re-detect.";
      }
      if (!ok) { sendJson(req, 200, "{\"ok\":false,\"error\":\"imaging source radio unavailable\"}"); return; }
      JsonDocument d;
      d["ok"] = true; d["mode"] = mode; d["summary"] = summary; d["calibrated"] = calib;
      JsonArray a = d["points"].to<JsonArray>();
      for (auto& p : spec) {
        JsonObject o = a.add<JsonObject>();
        o["mhz"] = p.freqHz / 1e6f; o["dbm"] = p.powerDbm; o["snr"] = p.snrDb;
      }
      String s; serializeJson(d, s);
      sendJson(req, 200, s);
    };
  };
  _server.on("/api/imaging/channel-heatmap", HTTP_POST, imagingHandler("channel-heatmap"));
  _server.on("/api/imaging/subghz-survey", HTTP_POST, imagingHandler("subghz-survey"));
  _server.on("/api/imaging/fusion", HTTP_POST, imagingHandler("fusion"));
  _server.on("/api/imaging/rssi-ranging", HTTP_POST, imagingHandler("rssi-ranging"));

  // ── Settings (GET masks secrets; POST accepts only provided fields) ──
  _server.on("/api/settings", HTTP_GET, [](AsyncWebServerRequest* req) {
    Settings& s = Settings::instance();
    JsonDocument d;
    d["apSsid"] = s.apSsid(); d["apPassSet"] = s.apPass().length() > 0;
    d["staSsid"] = s.staSsid(); d["staPassSet"] = s.staPass().length() > 0;
    d["cc1101Mode"] = s.cc1101Mode(); d["nrf24Mode"] = s.nrf24Mode();
    d["aiEnabled"] = s.aiEnabled(); d["aiBaseUrl"] = s.aiBaseUrl();
    d["aiModel"] = s.aiModel(); d["aiKeySet"] = s.aiApiKey().length() > 0;
    d["watchdog"] = s.watchdogEnabled(); d["telemetry"] = s.telemetryEnabled();
    String out; serializeJson(d, out);
    sendJson(req, 200, out);
  });
  _server.on("/api/settings", HTTP_POST, [](AsyncWebServerRequest* req) {
    JsonDocument body; String payload;
    if (req->hasParam("body", true)) payload = req->getParam("body", true)->value();
    if (payload.isEmpty() || deserializeJson(body, payload)) {
      sendJson(req, 400, "{\"ok\":false,\"error\":\"invalid JSON\"}"); return;
    }
    Settings& s = Settings::instance();
    if (body["apSsid"]) s.setAp(body["apSsid"] | s.apSsid(), body["apPass"] | s.apPass());
    if (body["staSsid"]) s.setSta(body["staSsid"] | s.staSsid(), body["staPass"] | s.staPass());
    uint8_t cc = body["cc1101Mode"] | s.cc1101Mode();
    uint8_t nrf = body["nrf24Mode"] | s.nrf24Mode();
    if (cc > 2) cc = 2; if (nrf > 2) nrf = 2;
    s.setRadioModes(cc, nrf);
    s.setAi(body["aiBaseUrl"] | s.aiBaseUrl(),
            body["aiApiKey"] | s.aiApiKey(),
            body["aiModel"] | s.aiModel(),
            body["aiEnabled"] | s.aiEnabled());
    if (body["watchdog"]) s.setWatchdog(body["watchdog"] | s.watchdogEnabled());
    if (body["telemetry"]) s.setTelemetry(body["telemetry"] | s.telemetryEnabled());
    s.save();
    sendJson(req, 200, "{\"ok\":true}");
  });

  // ── AI agent ──
  _server.on("/api/ai/status", HTTP_GET, [](AsyncWebServerRequest* req) {
    sendJson(req, 200, g_ai.statusJson());
  });
  _server.on("/api/ai/ask", HTTP_POST, [](AsyncWebServerRequest* req) {
    JsonDocument body; String payload;
    if (req->hasParam("body", true)) payload = req->getParam("body", true)->value();
    if (payload.isEmpty() || deserializeJson(body, payload)) {
      sendJson(req, 400, "{\"ok\":false,\"error\":\"invalid JSON\"}"); return;
    }
    String q = body["question"] | "";
    if (q.isEmpty()) { sendJson(req, 400, "{\"ok\":false,\"error\":\"empty question\"}"); return; }
    // Compact RF context so the agent starts grounded.
    JsonDocument ctx;
    ctx["radios"] = JsonArray();
    for (auto& r : g_radios.radios()) {
      JsonObject o = ctx["radios"].add<JsonObject>();
      o["name"] = r.name; o["present"] = r.present; o["healthy"] = r.healthy;
      o["detail"] = r.detail;
    }
    String ctxStr; serializeJson(ctx, ctxStr);
    AiAgent::Result res = g_ai.ask(q, ctxStr);
    JsonDocument d;
    d["ok"] = res.ok;
    if (res.ok) { d["text"] = res.text; d["toolRounds"] = res.toolRounds; }
    else d["error"] = res.error;
    String out; serializeJson(d, out);
    sendJson(req, 200, out);
  });

  // ── OTA upload (raw firmware.bin body) ──
  _server.on("/api/ota", HTTP_POST,
    [](AsyncWebServerRequest* req) {
      req->send(200, "application/json", "{\"ok\":true,\"rebooting\":true}");
    },
    [](AsyncWebServerRequest* req, String filename, size_t index, uint8_t* data, size_t len, bool final) {
      (void)filename;
      if (!index) {
        if (!Update.begin(UPDATE_SIZE_UNKNOWN)) { Update.end(false); return; }
      }
      if (Update.write(data, len) != len) { Update.end(false); return; }
      if (final) {
        if (!Update.end(true)) { Serial.println("[ota] failed"); return; }
        Serial.println("[ota] success — rebooting");
        delay(300);
        ESP.restart();
      }
    });

  // ── Restart ──
  _server.on("/api/restart", HTTP_POST, [](AsyncWebServerRequest* req) {
    req->send(200, "application/json", "{\"ok\":true}");
    delay(400);
    ESP.restart();
  });

  _server.begin();
  _begun = true;
  Serial.printf("[web] dashboard on http://%s/\n", WiFi.localIP().toString().c_str());
}

void WebServer::loop() {
  if (!_begun) return;
  _ws.cleanupClients();
}

String WebServer::localIp() { return WiFi.localIP().toString(); }
uint16_t WebServer::wsClients() { return (uint16_t)_ws.count(); }
