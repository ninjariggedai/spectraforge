/* SpectraForge dashboard app — talks to the device REST API + WebSocket. */
"use strict";
const $ = (s) => document.querySelector(s);
const $$ = (s) => [...document.querySelectorAll(s)];

// ── Board address resolution ────────────────────────────────────────────────
// The same dashboard runs three ways: served by the board itself, hosted
// (GitHub Pages), or downloaded and self-hosted (e.g. http://localhost).
// Order: ?device= (saved) → the board that served this page → saved setting →
// http://192.168.4.1 (the default AP address).
const DEVICE_KEY = "sf.deviceBase";
const DEFAULT_DEVICE = "http://192.168.4.1";
const HOSTED_APP = "https://ninjariggedai.github.io/spectraforge/app/";
function normalizeBase(v) {
  v = (v || "").trim();
  if (!v) return "";
  if (!/^[a-z]+:\/\//i.test(v)) v = "http://" + v;
  try {
    const u = new URL(v);
    return /^https?:$/.test(u.protocol) && u.hostname ? u.origin : "";
  } catch (_) { return ""; }
}
const store = {
  get() { try { return localStorage.getItem(DEVICE_KEY) || ""; } catch (_) { return ""; } },
  set(v) { try { v ? localStorage.setItem(DEVICE_KEY, v) : localStorage.removeItem(DEVICE_KEY); } catch (_) {} },
};
const queryDevice = normalizeBase(new URLSearchParams(location.search).get("device") || "");
if (queryDevice) store.set(queryDevice);
let deviceBase = queryDevice || normalizeBase(store.get()) || DEFAULT_DEVICE;
let deviceConnected = false;
let deviceInfo = null;
let wsGen = 0;

// Chrome/Edge let an HTTPS page reach a LAN board after a "local network
// access" permission; naming the address space lifts the mixed-content block.
function fetchOpts(base, opts) {
  const u = new URL(base);
  if (location.protocol === "https:" && u.protocol === "http:" &&
      !/^(localhost|127\.|\[::1\])/.test(u.hostname)) opts.targetAddressSpace = "local";
  return opts;
}
async function timedFetch(base, path, opts = {}, timeout = 15000) {
  const ctl = new AbortController();
  const t = setTimeout(() => ctl.abort(), timeout);
  try {
    const res = await fetch(base + path, fetchOpts(base, { cache: "no-store", signal: ctl.signal, ...opts }));
    const text = await res.text();
    return { res, text };
  } finally { clearTimeout(t); }
}
async function probe(base, timeout = 4000) {
  try {
    const { res, text } = await timedFetch(base, "/api/info", {}, timeout);
    const info = res.ok ? JSON.parse(text) : null;
    return info && info.name === "SpectraForge" ? info : null;
  } catch (_) { return null; }
}

async function lnaState() {
  try { return (await navigator.permissions.query({ name: "local-network" })).state; } catch (_) {}
  // Chrome/Edge 142+ without that name use the older one. Never ask earlier
  // versions for it: Google warns the query can crash the tab there.
  if (+(navigator.userAgent.match(/Chrome\/(\d+)/) || [])[1] >= 142) {
    try { return (await navigator.permissions.query({ name: "local-network-access" })).state; } catch (_) {}
  }
  return "unsupported";
}
async function connectHelp() {
  const where = "No answer from a board at " + deviceBase + ". ";
  const wifi = "Join the Wi-Fi network “SpectraForge” (password: spectraforge) and keep it even if your phone says it has no internet (turn mobile data off if needed).";
  if (location.protocol !== "https:") return where + wifi;
  const state = await lnaState();
  if (state === "denied") return where + "This app is blocked from your local network — allow “Local network access” in the site settings, then Connect.";
  if (state === "unsupported") return where + "This browser may not let a secure app reach the board: use Chrome or Edge, or open " + deviceBase + " directly. " + wifi;
  return where + wifi + " If the browser asks to access devices on your local network, tap Allow.";
}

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
function setBadge() {
  const badge = $("#wsBadge");
  const live = ws && ws.readyState === 1;
  badge.textContent = !deviceConnected ? "offline" : live ? "live" : "connected";
  badge.className = "badge " + (deviceConnected ? "ok" : "warn");
}
function setConnected(ok) {
  const changed = ok !== deviceConnected;
  deviceConnected = ok;
  $("#connState").textContent = ok ? "connected to " + new URL(deviceBase).host : "not connected";
  setBadge();
  if (ok) showBanner(null);
  else connectHelp().then((m) => { if (!deviceConnected) showBanner(m); });
  return changed;
}
function showInfo(info) {
  deviceInfo = info;
  $("#chipLine").firstChild.textContent = (info.chip || "ESP32") + " · ";
  $("#fwVersion").textContent = "v" + (info.version || "");
  $("#deviceInfo").textContent = JSON.stringify(info, null, 2);
  checkSync();
}
function checkSync() {
  const el = $("#syncNote");
  const mine = $("#setPwaVersion")?.value;
  if (!el || !mine || !deviceInfo) return;
  const theirs = deviceInfo.dashboard;
  el.hidden = theirs === mine;
  el.textContent = theirs
    ? "The dashboard stored on the board is v" + theirs + " and this app is v" + mine + ". Re-flash the board (or reload this app) to match them."
    : "This board runs older firmware (v" + (deviceInfo.version || "?") + "). Re-flash it from the web flasher to get the matching dashboard and radio fixes.";
}
function onBoardFound(info) {
  const wasOff = !deviceConnected;
  setConnected(true);
  showInfo(info);
  if (!ws) connectWs();
  if (wasOff) { refreshRadios(); refreshAiStatus(); }
}
async function connect() {
  const base = deviceBase;
  $("#connState").textContent = "connecting…";
  busy++; // hold the heartbeat while the browser may be showing its permission prompt
  try {
    const prompting = location.protocol === "https:" && (await lnaState()) === "prompt";
    const info = await probe(base, prompting ? 60000 : 8000);
    if (base !== deviceBase) return; // the address changed while waiting
    if (info) onBoardFound(info); else setConnected(false);
  } finally { busy--; }
}
function reconnectDevice() {
  wsGen++; // invalidate any pending WS reconnect from the old address
  clearTimeout(wsTimer);
  try { if (ws) ws.close(); } catch (_) {}
  ws = null; wsRetry = 0;
  deviceConnected = false; deviceInfo = null;
  settingsLoaded = false;
  return connect();
}
// Heartbeat: notices a board that was unplugged or has just come back.
let busy = 0, misses = 0;
setInterval(async () => {
  if (busy || document.hidden) return;
  const base = deviceBase;
  const info = await probe(base);
  if (base !== deviceBase || busy) return;
  if (info) { misses = 0; if (!deviceConnected) onBoardFound(info); }
  else if (deviceConnected && ++misses >= 2) setConnected(false);
}, 5000);

$("#btnBannerSave")?.addEventListener("click", () => {
  const raw = $("#bannerDevice")?.value || "";
  const v = normalizeBase(raw);
  if (raw.trim() && !v) { showBanner("That address is not valid. Example: http://192.168.4.1"); return; }
  store.set(v);
  deviceBase = v || DEFAULT_DEVICE;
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
  if (!window.isSecureContext) {
    alert("The page served by the board can't be installed (it is plain HTTP). While online, open " + HOSTED_APP + " in Chrome or Edge and install from there, or use “Add to Home screen” for a shortcut.");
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
  updateRequested = true;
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
let reloadingForUpdate = false, updateRequested = false;
if (window.matchMedia("(display-mode: standalone)").matches) $("#btnInstallPwa").hidden = true;
if ("serviceWorker" in navigator) {
  navigator.serviceWorker.addEventListener("controllerchange", () => {
    // Reload only when the user asked; a first install must not reload mid-scan.
    if (reloadingForUpdate || !updateRequested) return;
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
      checkSync();
    }
  } catch (_) {}
}

// ── Tabs ────────────────────────────────────────────────────────────────────
$$(".tab").forEach((t) => t.addEventListener("click", () => {
  requestAnimationFrame(redraw);
  $$(".tab").forEach((x) => x.classList.toggle("active", x === t));
  $$(".panel").forEach((p) => p.classList.toggle("active", p.id === "tab-" + t.dataset.tab));
  if (t.dataset.tab === "radios") refreshRadios();
  if (t.dataset.tab === "settings") refreshSettings();
  if (t.dataset.tab === "agent") refreshAiStatus();
}));

// ── WebSocket live stream ───────────────────────────────────────────────────
// Optional extra: every scan any dashboard runs is pushed to all of them.
// Connection state comes from the HTTP heartbeat, not from this socket.
let wsTimer = 0, lastSeq = 0;
function connectWs() {
  clearTimeout(wsTimer);
  const gen = wsGen;
  const u = new URL(deviceBase);
  let sock;
  try { sock = new WebSocket(`${u.protocol === "https:" ? "wss:" : "ws:"}//${u.host}/ws`); }
  catch (_) { ws = null; return; }
  ws = sock;
  sock.onopen = () => { if (gen === wsGen) { wsRetry = 0; setBadge(); } };
  sock.onmessage = (ev) => {
    if (gen !== wsGen) return;
    try {
      const m = JSON.parse(ev.data);
      if (m.type === "spectrum") showSpectrum(m);
    } catch (_) {}
  };
  sock.onclose = () => {
    if (gen !== wsGen) return;
    ws = null; setBadge();
    wsRetry++;
    wsTimer = setTimeout(() => { if (deviceConnected) connectWs(); else wsRetry = 0; },
      Math.min(15000, 1000 * Math.pow(1.6, wsRetry)));
  };
  sock.onerror = () => { try { sock.close(); } catch (_) {} };
}
function showSpectrum(m) {
  if (m.seq && m.seq === lastSeq) return; // same scan via HTTP and WebSocket
  lastSeq = m.seq || 0;
  lastSpectrum = m; drawSpectrum(m); pushWaterfall(m); updateReadout(m);
}

// ── Canvas rendering ────────────────────────────────────────────────────────
// Draw in CSS pixels (scaled for the screen) so labels stay legible on phones.
function fitCanvas(cv) {
  const w = Math.round(cv.clientWidth) || 320;
  const h = cv.id === "waterfallCanvas" ? 220 : Math.round(Math.max(220, Math.min(360, w * 0.45)));
  const r = window.devicePixelRatio || 1;
  cv.width = Math.round(w * r); cv.height = Math.round(h * r);
  cv.style.height = h + "px";
  const ctx = cv.getContext("2d");
  ctx.setTransform(r, 0, 0, r, 0, 0);
  return { ctx, W: w, H: h };
}
function drawSpectrum(m) {
  const cv = $("#spectrumCanvas");
  if (!cv.clientWidth) return; // hidden: redrawn when shown
  const { ctx, W, H } = fitCanvas(cv), pad = W < 500 ? 38 : 44;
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
  const label = `peak ${(pts[pi].mhz).toFixed(2)} MHz · ${pts[pi].dbm.toFixed(1)} dBm`;
  const lw = ctx.measureText(label).width;
  ctx.fillText(label, Math.max(4, Math.min(W - lw - 4, x(pi) - lw / 2)), Math.max(14, y(pts[pi].dbm) - 10));
  // axis labels
  ctx.fillStyle = "#8ea3c3";
  ctx.fillText((pts[0].mhz).toFixed(1) + " MHz", pad, H - 14);
  const last = pts[pts.length - 1].mhz;
  ctx.fillText(last.toFixed(1) + " MHz", W - pad - 70, H - 14);
  if (m.calibrated === false) ctx.fillText("(relative levels)", W - pad - 95, 16);
}

function pushWaterfall(m) {
  const pts = m.points || [];
  if (!pts.length) return;
  const band = pts.length + ":" + pts[0].mhz.toFixed(1) + ":" + pts[pts.length - 1].mhz.toFixed(1);
  if (band !== waterfallBand) { waterfallRows = []; waterfallBand = band; }
  waterfallRows.push(pts.map((p) => p.dbm));
  if (waterfallRows.length > 90) waterfallRows.shift();
  drawWaterfall();
}
function drawWaterfall() {
  const cv = $("#waterfallCanvas");
  if (!cv.clientWidth || !waterfallRows.length) return;
  const { ctx, W, H } = fitCanvas(cv);
  ctx.fillStyle = "#05080f"; ctx.fillRect(0, 0, W, H);
  let lo = Infinity, hi = -Infinity;
  waterfallRows.flat().forEach((v) => { lo = Math.min(lo, v); hi = Math.max(hi, v); });
  const span = Math.max(6, hi - lo);
  const cellW = W / Math.max(1, waterfallRows[0].length), cellH = H / waterfallRows.length;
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
  lastImaging = [points, title];
  const cv = $("#imagingCanvas");
  if (!cv.clientWidth) return;
  const { ctx, W, H } = fitCanvas(cv), pad = W < 500 ? 16 : 44;
  ctx.clearRect(0, 0, W, H);
  ctx.fillStyle = "#05080f"; ctx.fillRect(0, 0, W, H);
  ctx.fillStyle = "#e6eefc"; ctx.font = "14px sans-serif";
  ctx.fillText(title, pad, 24, W - pad * 2);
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

let waterfallBand = "", lastImaging = null;
function redraw() {
  if (lastSpectrum) drawSpectrum(lastSpectrum);
  drawWaterfall();
  if (lastImaging) drawImaging(...lastImaging);
}
window.addEventListener("resize", redraw);

// ── API helpers ─────────────────────────────────────────────────────────────
// Never throws: callers check r.error.
async function api(path, { method = "GET", body, timeout = 20000 } = {}) {
  const opts = { method };
  if (body !== undefined) {
    // Form-encoded "body=<json>" is the only shape every released firmware can
    // read (raw application/json was silently dropped), and needs no preflight.
    opts.headers = { "Content-Type": "application/x-www-form-urlencoded" };
    opts.body = "body=" + encodeURIComponent(JSON.stringify(body));
  }
  busy++;
  try {
    const { res, text } = await timedFetch(deviceBase, path, opts, timeout);
    misses = 0;
    try { return JSON.parse(text); } catch (_) { return { ok: false, error: "board answered HTTP " + res.status }; }
  } catch (_) {
    return { ok: false, error: "no answer from the board at " + deviceBase };
  } finally { busy--; }
}
async function runScan() {
  const radio = +$("#liveRadio").value;
  const fMin = parseFloat($("#fMin").value), fMax = parseFloat($("#fMax").value);
  const steps = Math.min(256, Math.max(8, +$("#steps").value || 96));
  if (!(fMax > fMin)) { $("#roClassify").textContent = "Freq max must be higher than freq min."; return null; }
  if (!deviceConnected) { $("#roClassify").textContent = "Not connected to a board — join SpectraForge Wi-Fi, then Connect."; return null; }
  $("#btnScan").disabled = true;
  try {
    const r = await api("/api/scan", { method: "POST", body: { radio, fMinMHz: fMin, fMaxMHz: fMax, steps } });
    if (r.points) {
      showSpectrum(r);
      $("#roClassify").textContent = r.calibrated === false ? "Levels are relative / carrier-detect on this radio." : "";
    } else {
      $("#roClassify").textContent = "Scan failed: " + (r.error || "unknown");
    }
    return r;
  } finally { $("#btnScan").disabled = false; }
}
async function runClassify() {
  const radio = +$("#liveRadio").value;
  const r = await api("/api/classify", { method: "POST", body: { radio } });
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
  redraw();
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
  if (r.error) { $("#radioCards").innerHTML = "<p class='muted'>Connect to a board to see its radios.</p>"; return; }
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
  const r = await api("/api/radios/redetect", { method: "POST" });
  if (r.error) $("#roClassify").textContent = "Re-detect failed: " + r.error;
  $("#btnRedetect").disabled = false;
  refreshRadios();
});
$("#btnTx").addEventListener("click", async () => {
  const body = {
    radio: +$("#txRadio").value,
    freqMHz: parseFloat($("#txFreq").value),
    payload: $("#txPayload").value,
  };
  const r = await api("/api/transmit", { method: "POST", body });
  $("#txResult").textContent = r.ok ? "Transmitted ✓" : "Failed: " + (r.error || "unknown");
});

// ── Imaging tab ─────────────────────────────────────────────────────────────
$$(".imaging-btn").forEach((b) => b.addEventListener("click", async () => {
  const mode = b.dataset.mode;
  b.disabled = true;
  try {
    const r = await api("/api/imaging/" + mode, { method: "POST", body: {} });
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
  $("#aiStatus").textContent = s.error ? "Connect to a board to use the agent." : s.configured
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
  const r = await api("/api/ai/ask", { method: "POST", body: { question: q }, timeout: 90000 });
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
let settingsLoaded = false;
async function refreshSettings() {
  const devEl = $("#setDeviceBase");
  if (devEl) devEl.value = deviceBase;
  const st = $("#deviceBaseStatus");
  if (st) st.textContent = deviceConnected
    ? "Connected to " + deviceBase + ". Saving settings reconnects this browser to the new address."
    : "Not connected. Set the board address here (or in the banner above), then save.";
  const s = await api("/api/settings");
  settingsLoaded = !s.error;
  if (s.error) return;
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
  if (newBase) store.set(newBase);
  if (newBase && newBase !== deviceBase) {
    deviceBase = newBase;
    await reconnectDevice();
    await refreshSettings();
    resultEl.textContent = deviceConnected ? "Connected to the new address — its settings are loaded." : "Address saved. No board answered there yet.";
    return;
  }
  if (!settingsLoaded) {
    await refreshSettings();
    resultEl.textContent = settingsLoaded ? "Loaded the board's settings — check them, then Save." : "Not saved: the board is not answering.";
    return;
  }
  const pass = $("#setApPass").value;
  if (pass && (pass.length < 8 || pass.length > 63)) { resultEl.textContent = "AP password must be 8–63 characters."; return; }
  const body = {
    apSsid: $("#setApSsid").value.trim() || undefined,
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
  const r = await api("/api/settings", { method: "POST", body });
  if (r.ok) {
    resultEl.textContent = "Saved ✓ on the board (AP/radio changes apply after a restart).";
    refreshAiStatus();
  } else {
    resultEl.textContent = "Could not save: " + (r.error || "board rejected the settings");
  }
});
$("#btnOta").addEventListener("click", async () => {
  const f = $("#otaFile").files[0];
  if (!f) { $("#otaResult").textContent = "Choose a firmware.bin first."; return; }
  $("#btnOta").disabled = true;
  $("#otaResult").textContent = "Uploading… do not power off.";
  busy++;
  try {
    const fd = new FormData();
    fd.append("firmware", f, f.name);
    const { res, text } = await timedFetch(deviceBase, "/api/ota", { method: "POST", body: fd }, 180000);
    let r = {}; try { r = JSON.parse(text); } catch (_) {}
    $("#otaResult").textContent = res.ok && r.ok !== false ? "Uploaded — board rebooting…" : "OTA failed: " + (r.error || "HTTP " + res.status);
  } catch (_) {
    // v1.0.0 firmware reboots before it can reply.
    $("#otaResult").textContent = "Connection closed during upload. Wait 20 s, rejoin the board Wi-Fi and check the version below.";
  } finally { busy--; $("#btnOta").disabled = false; }
});
$("#btnRestart").addEventListener("click", async () => {
  if (!confirm("Restart the device?")) return;
  await api("/api/restart", { method: "POST", timeout: 5000 });
  $("#otaResult").textContent = "Restarting…";
});

// ── Boot ────────────────────────────────────────────────────────────────────
(async function boot() {
  loadPwaVersion();
  $("#connState").textContent = "connecting…";
  // Served by the board itself (AP address, .local or its router IP)?
  if (!queryDevice && location.protocol === "http:") {
    const own = await probe(location.origin, 3000);
    if (own) deviceBase = location.origin;
  }
  await connect();
  if (deviceConnected) runScan();
})();
