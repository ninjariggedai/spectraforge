/* SpectraForge dashboard app — talks to the device REST API + WebSocket. */
"use strict";
const $ = (s) => document.querySelector(s);
const $$ = (s) => [...document.querySelectorAll(s)];

// ── Board address resolution ────────────────────────────────────────────────
// The same dashboard runs three ways: served by the board itself, hosted
// (GitHub Pages), or downloaded and self-hosted (e.g. http://localhost).
// Resolution order: ?device= param (saved) → saved setting → self when the
// page is served by the board → http://192.168.4.1 (the default AP address).
const DEVICE_KEY = "sf.deviceBase";
const DEFAULT_DEVICE = "http://192.168.4.1";
function normalizeBase(v) {
  v = (v || "").trim();
  if (!v) return "";
  if (!/^https?:\/\//i.test(v)) v = "http://" + v;
  return v.replace(/\/+$/, "");
}
function isBoardOrigin() {
  const h = location.hostname;
  return h === "192.168.4.1" || /\.local$/i.test(h);
}
function resolveDeviceBase() {
  try {
    const q = new URLSearchParams(location.search).get("device");
    if (q) {
      const n = normalizeBase(q);
      if (n) { try { localStorage.setItem(DEVICE_KEY, n); } catch (_) {} return n; }
    }
    const saved = normalizeBase(localStorage.getItem(DEVICE_KEY) || "");
    if (saved) return saved;
  } catch (_) {}
  if (isBoardOrigin()) return location.origin;
  return DEFAULT_DEVICE;
}
let deviceBase = resolveDeviceBase();
let deviceConnected = false;
let wsGen = 0;

function showBanner(msg) {
  const b = $("#connBanner");
  if (!b) return;
  if (msg) {
    $("#connBannerText").textContent = msg;
    const inp = $("#bannerDevice");
    if (inp && !inp.value) inp.value = deviceBase;
    b.hidden = false;
  } else {
    b.hidden = true;
  }
}
function setConnected(ok) {
  deviceConnected = ok;
  if (ok) {
    showBanner(null);
  } else {
    showBanner("Not connected to a board at " + deviceBase + " — join the board Wi-Fi network “SpectraForge” (password: spectraforge), then Connect. Board address:");
  }
}
function reconnectDevice() {
  wsGen++; // invalidate any pending WS reconnect from the old address
  try { if (ws) ws.close(); } catch (_) {}
  ws = null; wsRetry = 0;
  connectWs();
  bootProbe();
}
$("#btnBannerSave")?.addEventListener("click", () => {
  const v = normalizeBase($("#bannerDevice")?.value || "");
  try { if (v) localStorage.setItem(DEVICE_KEY, v); else localStorage.removeItem(DEVICE_KEY); } catch (_) {}
  deviceBase = v || (isBoardOrigin() ? location.origin : DEFAULT_DEVICE);
  reconnectDevice();
});

let ws = null, wsRetry = 0, lastSpectrum = null, waterfallRows = [];
let deferredPwaPrompt = null;

window.addEventListener("beforeinstallprompt", (e) => {
  e.preventDefault();
  deferredPwaPrompt = e;
  const b = $("#btnInstallPwa");
  if (b) { b.hidden = false; b.textContent = "Install app"; }
});
window.addEventListener("appinstalled", () => {
  const b = $("#btnInstallPwa");
  if (b) { b.hidden = true; }
});
$("#btnInstallPwa")?.addEventListener("click", async () => {
  const btn = $("#btnInstallPwa");
  if (deferredPwaPrompt) {
    deferredPwaPrompt.prompt();
    const choice = await deferredPwaPrompt.userChoice;
    deferredPwaPrompt = null;
    if (btn) btn.hidden = choice.outcome !== "accepted";
    return;
  }
  // No prompt available (already installed, non-Chromium browser, file://
  // opening, or engagement criteria not yet met). Never do nothing
  // silently: tell the user exactly what to tap in their browser.
  const ua = navigator.userAgent || "";
  const msg = /iphone|ipad|ipod/i.test(ua)
    ? "On iPhone/iPad tap Share → Add to Home Screen."
    : "Use your browser menu (⋮): “Install app” / “Add to Home screen”. Best in Chrome or Edge over http://localhost or HTTPS. If you opened this file directly (file://), serve the folder instead: python3 -m http.server 8000";
  if (btn) { btn.textContent = "Install app — see menu ⋮"; }
  alert(msg);
});
// Service workers require a secure context (HTTPS or localhost). The board
// serves plain HTTP at 192.168.4.1, where registration is rejected — gate it
// so the board-served dashboard still runs as a normal web page. Hosted and
// localhost copies register normally and auto-update (see registerSw).
let updateWorker = null;
function offerUpdate(worker) {
  updateWorker = worker;
  const btn = $("#btnUpdate");
  if (btn) btn.hidden = false;
}
$("#btnUpdate")?.addEventListener("click", () => {
  if (updateWorker) updateWorker.postMessage({ type: "SKIP_WAITING" });
  else if (navigator.serviceWorker?.controller) location.reload();
});
function watchRegistration(reg) {
  reg.addEventListener("updatefound", () => {
    const nw = reg.installing;
    if (!nw) return;
    nw.addEventListener("statechange", () => {
      if (nw.state !== "installed") return;
      if (navigator.serviceWorker.controller) offerUpdate(nw); // update ready; never yank mid-scan
      else if (updateWorker === null) updateWorker = nw; // first install: silent
    });
  });
  if (reg.waiting && navigator.serviceWorker.controller) offerUpdate(reg.waiting);
}
async function registerSw() {
  if (!("serviceWorker" in navigator) || !window.isSecureContext) return;
  try {
    const reg = await navigator.serviceWorker.register("sw.js");
    watchRegistration(reg);
    const check = () => { reg.update().catch(() => {}); };
    check();
    setInterval(check, 60 * 60 * 1000); // hourly background check
    document.addEventListener("visibilitychange", () => { if (!document.hidden) check(); });
    window.addEventListener("online", check);
  } catch (_) {}
}
let reloadingForUpdate = false;
if ("serviceWorker" in navigator) {
  navigator.serviceWorker.addEventListener("controllerchange", () => {
    if (reloadingForUpdate) return;
    reloadingForUpdate = true;
    location.reload();
  });
}
registerSw();
async function loadPwaVersion() {
  try {
    const r = await fetch("version.txt", { cache: "no-store" });
    if (r.ok) {
      const v = (await r.text()).trim();
      const el = $("#setPwaVersion");
      if (el) el.value = v;
    }
  } catch (_) {}
}

// ── Tabs ────────────────────────────────────────────────────────────────────
$$(".tab").forEach((t) => t.addEventListener("click", () => {
  $$(".tab").forEach((x) => x.classList.toggle("active", x === t));
  $$(".panel").forEach((p) => p.classList.toggle("active", p.id === "tab-" + t.dataset.tab));
  if (t.dataset.tab === "radios") refreshRadios();
  if (t.dataset.tab === "settings") refreshSettings();
  if (t.dataset.tab === "agent") refreshAiStatus();
}));

// ── WebSocket live stream ───────────────────────────────────────────────────
function connectWs() {
  const gen = wsGen;
  const u = new URL(deviceBase);
  const proto = u.protocol === "https:" ? "wss:" : "ws:";
  try { ws = new WebSocket(`${proto}//${u.host}/ws`); } catch (_) { setConnected(false); return; }
  ws.onopen = () => {
    if (gen !== wsGen) return;
    wsRetry = 0;
    $("#wsBadge").textContent = "WS live";
    $("#wsBadge").className = "badge ok";
    $("#connState").textContent = "connected to " + u.host;
    setConnected(true);
  };
  ws.onmessage = (ev) => {
    try {
      const m = JSON.parse(ev.data);
      if (m.type === "spectrum") { lastSpectrum = m; drawSpectrum(m); pushWaterfall(m); updateReadout(m); }
      if (m.type === "telemetry") { /* reserved for device stats */ }
    } catch (_) {}
  };
  ws.onclose = () => {
    if (gen !== wsGen) return;
    $("#wsBadge").textContent = "WS reconnecting…";
    $("#wsBadge").className = "badge warn";
    if (!deviceConnected) setConnected(false);
    wsRetry++;
    setTimeout(connectWs, Math.min(15000, 1000 * Math.pow(1.6, wsRetry)));
  };
  ws.onerror = () => { try { ws.close(); } catch (_) {} };
}

// ── Canvas rendering ────────────────────────────────────────────────────────
function drawSpectrum(m) {
  const cv = $("#spectrumCanvas"), ctx = cv.getContext("2d");
  const W = cv.width, H = cv.height, pad = 44;
  ctx.clearRect(0, 0, W, H);
  ctx.fillStyle = "#05080f"; ctx.fillRect(0, 0, W, H);
  const pts = m.points || [];
  if (!pts.length) { ctx.fillStyle = "#8ea3c3"; ctx.font = "14px sans-serif"; ctx.fillText("No spectrum data — run a scan.", 60, 60); return; }
  let lo = Infinity, hi = -Infinity;
  pts.forEach((p) => { lo = Math.min(lo, p.dbm); hi = Math.max(hi, p.dbm); });
  if (!isFinite(hi)) return;
  const span = Math.max(6, hi - lo);
  lo -= 1; hi += 1;
  // grid
  ctx.strokeStyle = "#16233d"; ctx.fillStyle = "#8ea3c3"; ctx.font = "11px sans-serif";
  for (let g = 0; g <= 4; g++) {
    const y = pad + (H - 2 * pad) * g / 4;
    ctx.beginPath(); ctx.moveTo(pad, y); ctx.lineTo(W - pad, y); ctx.stroke();
    ctx.fillText((hi - (hi - lo) * g / 4).toFixed(0) + " dBm", 2, y + 4);
  }
  const x = (i) => pad + (W - 2 * pad) * i / Math.max(1, pts.length - 1);
  const y = (v) => pad + (H - 2 * pad) * (1 - (v - lo) / (hi - lo));
  // fill
  ctx.beginPath();
  pts.forEach((p, i) => { i ? ctx.lineTo(x(i), y(p.dbm)) : ctx.moveTo(x(i), y(p.dbm)); });
  ctx.lineTo(x(pts.length - 1), H - pad); ctx.lineTo(x(0), H - pad); ctx.closePath();
  const grad = ctx.createLinearGradient(0, pad, 0, H - pad);
  grad.addColorStop(0, "rgba(34,211,238,.55)"); grad.addColorStop(1, "rgba(14,165,233,.04)");
  ctx.fillStyle = grad; ctx.fill();
  ctx.beginPath();
  pts.forEach((p, i) => { i ? ctx.lineTo(x(i), y(p.dbm)) : ctx.moveTo(x(i), y(p.dbm)); });
  ctx.strokeStyle = "#22d3ee"; ctx.lineWidth = 1.6; ctx.stroke();
  // peak marker
  let pi = 0; pts.forEach((p, i) => { if (p.dbm > pts[pi].dbm) pi = i; });
  ctx.fillStyle = "#fbbf24";
  ctx.beginPath(); ctx.arc(x(pi), y(pts[pi].dbm), 4, 0, 7); ctx.fill();
  ctx.font = "12px sans-serif";
  ctx.fillText(`peak ${(pts[pi].mhz).toFixed(2)} MHz · ${pts[pi].dbm.toFixed(1)} dBm`, x(pi) - 60, y(pts[pi].dbm) - 10);
  // axis labels
  ctx.fillStyle = "#8ea3c3";
  ctx.fillText((pts[0].mhz).toFixed(1) + " MHz", pad, H - 14);
  const last = pts[pts.length - 1].mhz;
  ctx.fillText(last.toFixed(1) + " MHz", W - pad - 70, H - 14);
  if (m.calibrated === false) ctx.fillText("(relative levels)", W - pad - 110, pad + 6);
}

function pushWaterfall(m) {
  const pts = m.points || [];
  if (!pts.length) return;
  waterfallRows.push(pts.map((p) => p.dbm));
  if (waterfallRows.length > 90) waterfallRows.shift();
  const cv = $("#waterfallCanvas"), ctx = cv.getContext("2d");
  const W = cv.width, H = cv.height;
  ctx.fillStyle = "#05080f"; ctx.fillRect(0, 0, W, H);
  let lo = Infinity, hi = -Infinity;
  waterfallRows.flat().forEach((v) => { lo = Math.min(lo, v); hi = Math.max(hi, v); });
  const span = Math.max(6, hi - lo);
  const cellW = W / Math.max(1, pts.length), cellH = H / waterfallRows.length;
  waterfallRows.forEach((row, r) => row.forEach((v, c) => {
    const t = (v - lo) / span;
    ctx.fillStyle = `hsl(${Math.round(240 - 240 * t)},90%,${Math.round(12 + 48 * t)}%)`;
    ctx.fillRect(c * cellW, r * cellH, cellW + 0.5, cellH + 0.5);
  }));
}

function updateReadout(m) {
  const pts = m.points || [];
  if (!pts.length) return;
  let peak = -Infinity, sum = 0, hot = 0;
  pts.forEach((p) => { peak = Math.max(peak, p.dbm); sum += p.dbm; if (p.dbm > -80) hot++; });
  $("#roPeak").textContent = peak.toFixed(1) + " dBm" + (m.calibrated === false ? " (rel)" : "");
  $("#roMean").textContent = (sum / pts.length).toFixed(1) + " dBm";
  $("#roOcc").textContent = Math.round(100 * hot / pts.length) + "%";
}

function drawImaging(points, title) {
  const cv = $("#imagingCanvas"), ctx = cv.getContext("2d");
  const W = cv.width, H = cv.height, pad = 44;
  ctx.clearRect(0, 0, W, H);
  ctx.fillStyle = "#05080f"; ctx.fillRect(0, 0, W, H);
  ctx.fillStyle = "#e6eefc"; ctx.font = "14px sans-serif";
  ctx.fillText(title, pad, 24);
  if (!points || !points.length) return;
  let lo = Infinity, hi = -Infinity;
  points.forEach((p) => { lo = Math.min(lo, p.dbm); hi = Math.max(hi, p.dbm); });
  const span = Math.max(6, hi - lo); lo -= 1; hi += 1;
  const x = (i) => pad + (W - 2 * pad) * i / Math.max(1, points.length - 1);
  const y = (v) => 40 + (H - 90) * (1 - (v - lo) / (hi - lo));
  ctx.beginPath();
  points.forEach((p, i) => { i ? ctx.lineTo(x(i), y(p.dbm)) : ctx.moveTo(x(i), y(p.dbm)); });
  ctx.strokeStyle = "#22d3ee"; ctx.lineWidth = 1.8; ctx.stroke();
  ctx.lineTo(x(points.length - 1), H - 40); ctx.lineTo(x(0), H - 40); ctx.closePath();
  ctx.fillStyle = "rgba(14,165,233,.25)"; ctx.fill();
  ctx.fillStyle = "#8ea3c3"; ctx.font = "11px sans-serif";
  ctx.fillText(points[0].mhz.toFixed(1) + " MHz", pad, H - 16);
  ctx.fillText(points[points.length - 1].mhz.toFixed(1) + " MHz", W - pad - 70, H - 16);
}

// ── API helpers ─────────────────────────────────────────────────────────────
async function api(path, opts = {}) {
  const res = await fetch(deviceBase + path, { headers: { "Content-Type": "application/json" }, ...opts });
  const text = await res.text();
  try { return JSON.parse(text); } catch (_) { return { raw: text, status: res.status }; }
}
async function runScan() {
  const radio = +$("#liveRadio").value;
  const fMin = parseFloat($("#fMin").value), fMax = parseFloat($("#fMax").value);
  const steps = Math.min(256, Math.max(8, +$("#steps").value || 96));
  $("#btnScan").disabled = true;
  try {
    if (!deviceConnected) { $("#roClassify").textContent = "Not connected to a board — join SpectraForge Wi-Fi, then Connect."; return null; }
    const r = await api("/api/scan", { method: "POST", body: JSON.stringify({ radio, fMinMHz: fMin, fMaxMHz: fMax, steps }) });
    if (r.points) {
      lastSpectrum = r; drawSpectrum(r); pushWaterfall(r); updateReadout(r);
      $("#roClassify").textContent = r.calibrated === false ? "Levels are relative / carrier-detect on this radio." : "";
    } else {
      $("#roClassify").textContent = "Scan failed: " + (r.error || "unknown");
    }
    return r;
  } finally { $("#btnScan").disabled = false; }
}
async function runClassify() {
  const radio = +$("#liveRadio").value;
  const r = await api("/api/classify", { method: "POST", body: JSON.stringify({ radio }) });
  $("#roClassify").textContent = r.ok
    ? `${r.protocol} · ${(100 * (r.confidence || 0)).toFixed(0)}% · ${r.centerMHz?.toFixed?.(2) ?? "?"} MHz · BW ${r.bandwidthKHz?.toFixed?.(0) ?? "?"} kHz · SNR ${r.snrDb?.toFixed?.(1) ?? "?"} dB — ${r.notes || ""}`
    : "Classify failed: " + (r.error || "unknown");
}
$("#btnScan").addEventListener("click", runScan);
$("#btnClassify").addEventListener("click", runClassify);
$("#liveMode").addEventListener("change", (e) => {
  const wf = e.target.value === "waterfall";
  $("#waterfallCanvas").hidden = !wf;
  $("#spectrumCanvas").hidden = wf;
});
$$("#presetRow .chip").forEach((b) => b.addEventListener("click", () => {
  $("#liveRadio").value = b.dataset.radio;
  $("#fMin").value = b.dataset.fmin; $("#fMax").value = b.dataset.fmax;
  $("#fCenter").value = (parseFloat(b.dataset.fmin) + parseFloat(b.dataset.fmax)) / 2;
  runScan();
}));

// ── Radios tab ──────────────────────────────────────────────────────────────
async function refreshRadios() {
  const r = await api("/api/radios");
  const names = ["Stock antenna", "CC1101 sub-GHz", "nRF24L01+ 2.4 GHz"];
  $("#radioCards").innerHTML = (r.radios || []).map((x) => `
    <div class="radio-card">
      <h4>${names[x.id] || x.name}</h4>
      <span class="pill ${x.present ? "on" : "off"}">${x.present ? "detected" : "absent"}</span>
      <span class="pill ${x.healthy ? "on" : "off"}">${x.healthy ? "healthy" : "not ready"}</span>
      <span class="pill">${x.canTransmit ? "TX" : "RX only"}</span>
      <span class="pill">${x.calibratedDbm ? "calibrated dBm" : "relative levels"}</span>
      <p class="muted">${x.detail || ""}<br/>${x.freqMinMHz}–${x.freqMaxMHz} MHz</p>
    </div>`).join("") || "<p class='muted'>No radio data.</p>";
}
$("#btnRedetect").addEventListener("click", async () => {
  $("#btnRedetect").disabled = true;
  await api("/api/radios/redetect", { method: "POST" });
  $("#btnRedetect").disabled = false;
  refreshRadios();
});
$("#btnTx").addEventListener("click", async () => {
  const body = {
    radio: +$("#txRadio").value,
    freqMHz: parseFloat($("#txFreq").value),
    payload: $("#txPayload").value,
  };
  const r = await api("/api/transmit", { method: "POST", body: JSON.stringify(body) });
  $("#txResult").textContent = r.ok ? "Transmitted ✓" : "Failed: " + (r.error || "unknown");
});

// ── Imaging tab ─────────────────────────────────────────────────────────────
$$(".imaging-btn").forEach((b) => b.addEventListener("click", async () => {
  const mode = b.dataset.mode;
  b.disabled = true;
  try {
    const r = await api("/api/imaging/" + mode, { method: "POST", body: "{}" });
    if (r.points) {
      const titles = {
        "channel-heatmap": "2.4 GHz channel heatmap (stock survey + nRF24 carrier detect)",
        "subghz-survey": "Sub-GHz survey (CC1101 RSSI, calibrated dBm)",
        "fusion": "Fusion panorama 300 MHz – 2.7 GHz (merged radios)",
        "rssi-ranging": "RSSI ranging (CC1101, log-distance model)",
      };
      drawImaging(r.points, titles[mode] || mode);
      $("#imagingText").textContent =
        (r.summary || "") + "\n" + (r.points || []).slice(0, 40).map((p) => `${p.mhz.toFixed(2)} MHz  ${p.dbm.toFixed(1)} dBm`).join("\n");
    } else {
      $("#imagingText").textContent = "Imaging failed: " + (r.error || "unknown (radio absent?)");
    }
  } finally { b.disabled = false; }
}));

// ── AI agent tab ────────────────────────────────────────────────────────────
async function refreshAiStatus() {
  const s = await api("/api/ai/status");
  $("#aiStatus").textContent = s.configured
    ? `Agent ready · model ${s.model} · endpoint ${s.baseUrl}`
    : "Agent not configured — set Base URL + API key + enable in Settings. On-device classification still works offline.";
}
function chatMsg(role, text) {
  const d = document.createElement("div");
  d.className = "msg " + role;
  d.textContent = text;
  $("#aiChat").appendChild(d);
  d.scrollIntoView({ behavior: "smooth" });
  return d;
}
async function askAgent(q) {
  if (!q.trim()) return;
  chatMsg("user", q);
  const pending = chatMsg("agent", "Agent is observing the RF environment…");
  const r = await api("/api/ai/ask", { method: "POST", body: JSON.stringify({ question: q }) });
  pending.textContent = r.ok ? r.text : ("Agent unavailable: " + (r.error || "unknown") + "\nTip: configure the agent in Settings, or use on-device Classify.");
}
$("#aiForm").addEventListener("submit", (e) => {
  e.preventDefault();
  const v = $("#aiInput").value;
  $("#aiInput").value = "";
  askAgent(v);
});
$$(".ai-preset").forEach((b) => b.addEventListener("click", () => askAgent(b.textContent)));

// ── Settings tab ────────────────────────────────────────────────────────────
async function refreshSettings() {
  const devEl = $("#setDeviceBase");
  if (devEl) devEl.value = deviceBase;
  const st = $("#deviceBaseStatus");
  if (st) st.textContent = deviceConnected
    ? "Connected to " + deviceBase + ". Saving settings reconnects this browser to the new address."
    : "Not connected. Set the board address here (or in the banner above), then save.";
  let s = {};
  try { s = await api("/api/settings"); } catch (_) { s = {}; }
  $("#setApSsid").value = s.apSsid || "";
  $("#setApPass").value = ""; $("#setApPass").placeholder = s.apPassSet ? "•••••••• (unchanged)" : "";
  $("#setStaSsid").value = s.staSsid || "";
  $("#setStaPass").value = ""; $("#setStaPass").placeholder = s.staPassSet ? "•••••••• (unchanged)" : "";
  $("#setCcMode").value = String(s.cc1101Mode ?? 0);
  $("#setNrfMode").value = String(s.nrf24Mode ?? 0);
  $("#setAiEnabled").checked = !!s.aiEnabled;
  $("#setAiBase").value = s.aiBaseUrl || "";
  $("#setAiKey").value = ""; $("#setAiKey").placeholder = s.aiKeySet ? "•••••••• (stored on device)" : "sk-…";
  $("#setAiModel").value = s.aiModel || "";
  $("#setWatchdog").checked = !!s.watchdog;
  $("#setTelemetry").checked = !!s.telemetry;
}
$("#settingsForm").addEventListener("submit", async (e) => {
  e.preventDefault();
  const resultEl = $("#settingsResult");
  resultEl.textContent = "Saving…";
  const newBase = normalizeBase($("#setDeviceBase")?.value || "");
  const baseChanged = newBase && newBase !== deviceBase;
  if (newBase) { try { localStorage.setItem(DEVICE_KEY, newBase); } catch (_) {} }
  const body = {
    apSsid: $("#setApSsid").value,
    apPass: $("#setApPass").value || undefined,
    staSsid: $("#setStaSsid").value,
    staPass: $("#setStaPass").value || undefined,
    cc1101Mode: +$("#setCcMode").value,
    nrf24Mode: +$("#setNrfMode").value,
    aiEnabled: $("#setAiEnabled").checked,
    aiBaseUrl: $("#setAiBase").value,
    aiApiKey: $("#setAiKey").value || undefined,
    aiModel: $("#setAiModel").value,
    watchdog: $("#setWatchdog").checked,
    telemetry: $("#setTelemetry").checked,
  };
  try {
    const r = await api("/api/settings", { method: "POST", body: JSON.stringify(body) });
    if (!r.ok) throw new Error(r.error || "board rejected the settings");
    resultEl.textContent = "Saved ✓ on the board (AP/radio changes apply on reboot).";
    if (baseChanged) {
      deviceBase = newBase;
      reconnectDevice();
    }
    refreshAiStatus();
  } catch (err) {
    resultEl.textContent = "Could not save — no answer from the board at " + deviceBase + ". Join Wi-Fi “SpectraForge” (password: spectraforge), check the board address, then Save again. (" + err.message + ")";
  }
});
$("#btnOta").addEventListener("click", async () => {
  const f = $("#otaFile").files[0];
  if (!f) { $("#otaResult").textContent = "Choose a firmware.bin first."; return; }
  $("#btnOta").disabled = true;
  $("#otaResult").textContent = "Uploading… do not power off.";
  try {
    const buf = await f.arrayBuffer();
    const res = await fetch(deviceBase + "/api/ota", { method: "POST", body: buf });
    $("#otaResult").textContent = res.ok ? "Uploaded — device rebooting…" : "OTA failed: HTTP " + res.status;
  } catch (err) {
    $("#otaResult").textContent = "OTA error: " + err.message;
  } finally { $("#btnOta").disabled = false; }
});
$("#btnRestart").addEventListener("click", async () => {
  if (!confirm("Restart the device?")) return;
  await api("/api/restart", { method: "POST" }).catch(() => {});
  $("#otaResult").textContent = "Restarting…";
});

// ── Boot ────────────────────────────────────────────────────────────────────
async function bootProbe() {
  try {
    const res = await fetch(deviceBase + "/api/info", { cache: "no-store" });
    if (!res.ok) throw new Error("HTTP " + res.status);
    const info = await res.json();
    setConnected(true);
    $("#chipLine").firstChild.textContent = (info.chip || "ESP32") + " · ";
    $("#fwVersion").textContent = "v" + (info.version || "");
    $("#deviceInfo").textContent = JSON.stringify(info, null, 2);
    if (info.radios) refreshRadios();
  } catch (_) {
    setConnected(false);
    $("#connState").textContent = "not connected — set board address";
  }
  refreshAiStatus();
}
(async function boot() {
  loadPwaVersion();
  connectWs();
  await bootProbe();
  if (deviceConnected) runScan().catch(() => {});
})();
