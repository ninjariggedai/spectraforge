#include "ai_agent.h"
#include "settings.h"
#include "radio_manager.h"
#include "dsp.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

extern RadioManager g_radios;

// System prompt: RF-physics-literate agent persona. The agent reasons about
// propagation, spectral occupancy, modulation fingerprints and link budgets,
// and must ground every claim in tool results (no hallucinated signals).
static const char* kSystemPrompt =
  "You are the SpectraForge RF intelligence agent running on an ESP32-class "
  "software-defined radio. You have expert knowledge of radio physics "
  "(Friis transmission, log-distance path loss, antenna gain, noise figure), "
  "spectral analysis (FFT windowing, occupied bandwidth, spectral masks, "
  "noise-floor estimation), waveform theory (OOK/ASK, FSK/GFSK/MSK, OFDM, "
  "DSSS, chirp/CSS), and quantum-limited detection concepts (matched "
  "filtering, Neyman-Pearson detection, SNR vs Eb/N0). "
  "RULES: (1) Never invent measurements — call tools to observe. "
  "(2) Distinguish calibrated dBm (CC1101) from relative/carrier-detect "
  "levels (stock IQ, nRF24 RPD) and say which you used. "
  "(3) Give actionable next steps: which band to scan, what gain/bandwidth "
  "to try, estimated range with stated assumptions. "
  "(4) Keep answers concise and structured. "
  "(5) You may only transmit via the provided tools on legal ISM/sub-GHz "
  "allocations; never suggest jamming or unlicensed cellular transmission.";

static JsonDocument toolDefinitions() {
  JsonDocument d;
  JsonArray tools = d.to<JsonArray>();
  auto add = [&](const char* name, const char* desc) {
    JsonObject t = tools.add<JsonObject>();
    t["type"] = "function";
    JsonObject f = t["function"].to<JsonObject>();
    f["name"] = name;
    f["description"] = desc;
    return f;
  };
  {
    JsonObject f = add("list_radios", "List detected radios (stock/CC1101/nRF24), bands and health.");
    f["parameters"] = JsonObject();
    f["parameters"]["type"] = "object";
  }
  {
    JsonObject f = add("scan_band", "Sweep a frequency band and return peak/occupancy statistics.");
    JsonObject p = f["parameters"].to<JsonObject>();
    p["type"] = "object";
    JsonObject props = p["properties"].to<JsonObject>();
    JsonObject radioProp = props["radio"].to<JsonObject>();
    radioProp["type"] = "string";
    JsonArray radioEnum = radioProp["enum"].to<JsonArray>();
    radioEnum.add("stock"); radioEnum.add("cc1101"); radioEnum.add("nrf24");
    JsonObject fMinProp = props["fMinMHz"].to<JsonObject>();
    fMinProp["type"] = "number";
    JsonObject fMaxProp = props["fMaxMHz"].to<JsonObject>();
    fMaxProp["type"] = "number";
    JsonObject stepsProp = props["steps"].to<JsonObject>();
    stepsProp["type"] = "integer";
    JsonArray req = p["required"].to<JsonArray>();
    req.add("radio"); req.add("fMinMHz"); req.add("fMaxMHz");
  }
  {
    JsonObject f = add("classify_signal", "Classify the signal at a radio's current tuning.");
    JsonObject p = f["parameters"].to<JsonObject>();
    p["type"] = "object";
    JsonObject props = p["properties"].to<JsonObject>();
    JsonObject radioProp = props["radio"].to<JsonObject>();
    radioProp["type"] = "string";
    JsonArray req = p["required"].to<JsonArray>();
    req.add("radio");
  }
  {
    JsonObject f = add("estimate_range", "Estimate transmitter distance from RSSI with log-distance path loss.");
    JsonObject p = f["parameters"].to<JsonObject>();
    p["type"] = "object";
    JsonObject props = p["properties"].to<JsonObject>();
    JsonObject rssiProp = props["rssiDbm"].to<JsonObject>();
    rssiProp["type"] = "number";
    JsonObject txProp = props["txPowerDbm"].to<JsonObject>();
    txProp["type"] = "number";
    JsonObject plProp = props["pathLossExp"].to<JsonObject>();
    plProp["type"] = "number";
    JsonArray req = p["required"].to<JsonArray>();
    req.add("rssiDbm");
  }
  return d;
}

static String radioNameToId(const String& s) {
  if (s.equalsIgnoreCase("cc1101")) return "cc1101";
  if (s.equalsIgnoreCase("nrf24") || s.equalsIgnoreCase("nrf")) return "nrf24";
  return "stock";
}
static RadioId parseRadio(const String& s) {
  String n = radioNameToId(s);
  if (n == "cc1101") return RadioId::Cc1101;
  if (n == "nrf24") return RadioId::Nrf24;
  return RadioId::Stock;
}
// (radioNameToId kept for tool-schema reuse; parseRadio is the call-site API)

// Executes one MCP-style tool call and returns its JSON result string.
static String executeTool(const String& name, const JsonDocument& args) {
  JsonDocument out;
  if (name == "list_radios") {
    out["radios"] = JsonArray();
    for (auto& r : g_radios.radios()) {
      JsonObject o = out["radios"].add<JsonObject>();
      o["id"] = (int)r.id; o["name"] = r.name; o["present"] = r.present;
      o["healthy"] = r.healthy; o["detail"] = r.detail;
      o["freqMinMHz"] = r.freqMinHz / 1e6f; o["freqMaxMHz"] = r.freqMaxHz / 1e6f;
      o["calibratedDbm"] = r.calibratedDbm;
    }
  } else if (name == "scan_band") {
    RadioId id = parseRadio(args["radio"] | "stock");
    uint32_t fMin = (uint32_t)((args["fMinMHz"] | 2400.0f) * 1e6f);
    uint32_t fMax = (uint32_t)((args["fMaxMHz"] | 2500.0f) * 1e6f);
    uint16_t steps = (uint16_t)(args["steps"] | 48);
    if (steps > 256) steps = 256;
    std::vector<SpectrumPoint> spec;
    bool ok = g_radios.scan(id, fMin, fMax, steps, spec);
    out["ok"] = ok;
    out["points"] = (int)spec.size();
    if (ok && !spec.empty()) {
      float peak = -1e9f, sum = 0; uint32_t pf = 0;
      for (auto& p : spec) { sum += p.powerDbm; if (p.powerDbm > peak) { peak = p.powerDbm; pf = p.freqHz; } }
      out["peakDbm"] = peak;
      out["peakMHz"] = pf / 1e6f;
      out["meanDbm"] = sum / spec.size();
      out["occupancy"] = dsp::occupancy(spec, fMin, fMax, -80.0f);
      SignalClassification c;
      if (dsp::classifySpectrum(spec, c)) {
        out["classification"] = c.protocol;
        out["confidence"] = c.confidence;
      }
    }
  } else if (name == "classify_signal") {
    RadioId id = parseRadio(args["radio"] | "stock");
    SignalClassification c;
    bool ok = g_radios.classify(id, c);
    out["ok"] = ok;
    if (ok) {
      out["protocol"] = c.protocol;
      out["confidence"] = c.confidence;
      out["centerMHz"] = c.centerFreqMHz;
      out["bandwidthKHz"] = c.bandwidthKHz;
      out["snrDb"] = c.snrDb;
      out["notes"] = c.notes;
    }
  } else if (name == "estimate_range") {
    float rssi = args["rssiDbm"] | -70.0f;
    float tx = args["txPowerDbm"] | 0.0f;
    float n = args["pathLossExp"] | 2.2f;
    out["distanceM"] = dsp::rssiToDistanceM(rssi, tx, n);
    out["assumptions"] = "log-distance model, -40 dBm at 1 m ref, n=" + String(n, 1);
  } else {
    out["error"] = "unknown tool";
  }
  String s;
  serializeJson(out, s);
  return s;
}

bool AiAgent::configured() const {
  Settings& s = Settings::instance();
  return s.aiEnabled() && s.aiApiKey().length() > 8 && s.aiBaseUrl().length() > 8;
}

String AiAgent::statusJson() {
  JsonDocument d;
  d["configured"] = configured();
  d["model"] = Settings::instance().aiModel();
  d["baseUrl"] = Settings::instance().aiBaseUrl();
  d["keySet"] = Settings::instance().aiApiKey().length() > 0;
  String s; serializeJson(d, s); return s;
}

AiAgent::Result AiAgent::ask(const String& question, const String& contextJson) {
  Result res;
  if (!configured()) {
    res.error = "AI agent not configured (set API base URL, key and enable it in Settings)";
    return res;
  }
  Settings& s = Settings::instance();
  String url = s.aiBaseUrl();
  if (url.endsWith("/")) url.remove(url.length() - 1);
  url += "/chat/completions";

  JsonDocument body;
  body["model"] = s.aiModel();
  body["temperature"] = 0.2f;
  JsonArray msgs = body["messages"].to<JsonArray>();
  JsonObject sys = msgs.add<JsonObject>();
  sys["role"] = "system"; sys["content"] = kSystemPrompt;
  if (!contextJson.isEmpty()) {
    JsonObject ctx = msgs.add<JsonObject>();
    ctx["role"] = "system";
    ctx["content"] = "Current device RF context (JSON): " + contextJson;
  }
  JsonObject user = msgs.add<JsonObject>();
  user["role"] = "user"; user["content"] = question;

  JsonDocument defs = toolDefinitions();
  body["tools"] = defs.as<JsonArray>();
  body["tool_choice"] = "auto";

  WiFiClientSecure client;
  client.setInsecure();  // device has no CA bundle management UI yet; key is NVS-only
  HTTPClient http;
  http.setTimeout(SF_AI_TIMEOUT_MS / 1000);
  http.begin(client, url);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Authorization", "Bearer " + s.aiApiKey());

  for (int round = 0; round < SF_AI_MAX_TOOL_ROUNDS; round++) {
    String payload;
    serializeJson(body, payload);
    int code = http.POST(payload);
    if (code < 200 || code >= 300) {
      res.error = "AI endpoint HTTP " + String(code);
      http.end();
      return res;
    }
    String resp = http.getString();
    JsonDocument rdoc;
    if (deserializeJson(rdoc, resp)) {
      res.error = "AI response parse failed";
      http.end();
      return res;
    }
    JsonObject msg = rdoc["choices"][0]["message"].as<JsonObject>();
    if (msg.isNull()) { res.error = "AI response missing message"; http.end(); return res; }

    JsonArray calls = msg["tool_calls"].as<JsonArray>();
    if (calls.isNull() || calls.size() == 0) {
      res.ok = true;
      res.text = msg["content"] | "";
      res.toolRounds = round;
      http.end();
      return res;
    }
    // Append assistant tool-call turn, execute each call, append results.
    JsonObject asst = msgs.add<JsonObject>();
    asst["role"] = "assistant";
    asst["content"] = msg["content"] | "";
    asst["tool_calls"] = calls;
    for (JsonObject call : calls) {
      String fname = call["function"]["name"] | "";
      String argStr = call["function"]["arguments"] | "{}";
      JsonDocument args;
      deserializeJson(args, argStr);
      String result = executeTool(fname, args);
      JsonObject tm = msgs.add<JsonObject>();
      tm["role"] = "tool";
      tm["tool_call_id"] = call["id"] | "";
      tm["content"] = result;
    }
    res.toolRounds = round + 1;
  }
  res.error = "AI agent exceeded tool-call rounds";
  http.end();
  return res;
}
