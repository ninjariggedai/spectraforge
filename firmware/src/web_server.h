#pragma once
#include <Arduino.h>
#include <ESPAsyncWebServer.h>

// Device-hosted dashboard server.
//  • Serves the PWA from SPIFFS (/webapp) with SPA fallback
//  • REST API under /api/* (JSON) for settings, radios, scans, AI
//  • WebSocket /ws streaming live spectrum frames + telemetry
//  • OTA firmware upload at POST /api/ota (with rollback via partitions)
class WebServer {
 public:
  void begin();
  void loop();
  String localIp();
  uint16_t wsClients();
  void broadcast(const String& json);

 private:
  AsyncWebServer _server{80};
  AsyncWebSocket _ws{"/ws"};
  bool _begun = false;
};
