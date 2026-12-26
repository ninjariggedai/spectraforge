/* SpectraForge site: hero spectrum animation, flasher status, reveals. */
(function () {
  "use strict";

  // ── Animated spectrum hero ────────────────────────────────────────────────
  var cv = document.getElementById("spectrumHero");
  if (cv) {
    var ctx = cv.getContext("2d");
    var W = cv.width, H = cv.height, pad = 46;
    var t = 0;
    var bins = 140;
    var vals = new Array(bins).fill(0).map(function () { return Math.random(); });
    function frame() {
      t += 0.035;
      ctx.clearRect(0, 0, W, H);
      ctx.fillStyle = "#05080f"; ctx.fillRect(0, 0, W, H);
      // gridlines + dBm labels
      ctx.strokeStyle = "#16233d"; ctx.fillStyle = "#8ea3c3"; ctx.font = "11px ui-monospace, monospace";
      for (var g = 0; g <= 4; g++) {
        var y = pad + (H - 2 * pad) * g / 4;
        ctx.beginPath(); ctx.moveTo(pad, y); ctx.lineTo(W - pad, y); ctx.stroke();
        ctx.fillText(String(-40 - g * 15), 8, y + 4);
      }
      ctx.fillText("dBm (rel.)", 8, pad - 12);
      // synthetic emitters: Wi-Fi-like wide bump, BLE-like narrow peaks, noise
      for (var i = 0; i < bins; i++) {
        var u = i / (bins - 1);
        var noise = 0.12 + 0.08 * Math.sin(t * 3 + i * 0.7) * Math.sin(t * 1.7 + i);
        var wifi = 0.62 * Math.exp(-Math.pow((u - 0.38) / 0.09, 2)) * (0.85 + 0.15 * Math.sin(t * 2 + i * 0.3));
        var ble1 = 0.5 * Math.exp(-Math.pow((u - 0.62) / 0.012, 2)) * (0.7 + 0.3 * Math.sin(t * 5));
        var ble2 = 0.42 * Math.exp(-Math.pow((u - 0.71) / 0.012, 2)) * (0.7 + 0.3 * Math.cos(t * 4));
        var spur = 0.3 * Math.exp(-Math.pow((u - 0.2) / 0.006, 2));
        var target = Math.min(1, noise + wifi + ble1 + ble2 + spur + Math.random() * 0.04);
        vals[i] += (target - vals[i]) * 0.35;
      }
      var x = function (i) { return pad + (W - 2 * pad) * i / (bins - 1); };
      var y = function (v) { return pad + (H - 2 * pad) * (1 - v); };
      // fill
      ctx.beginPath();
      vals.forEach(function (v, i) { i ? ctx.lineTo(x(i), y(v)) : ctx.moveTo(x(i), y(v)); });
      ctx.lineTo(x(bins - 1), H - pad); ctx.lineTo(x(0), H - pad); ctx.closePath();
      var grad = ctx.createLinearGradient(0, pad, 0, H - pad);
      grad.addColorStop(0, "rgba(34,211,238,.5)"); grad.addColorStop(1, "rgba(14,165,233,.04)");
      ctx.fillStyle = grad; ctx.fill();
      // trace
      ctx.beginPath();
      vals.forEach(function (v, i) { i ? ctx.lineTo(x(i), y(v)) : ctx.moveTo(x(i), y(v)); });
      ctx.strokeStyle = "#22d3ee"; ctx.lineWidth = 1.8; ctx.stroke();
      // peak marker
      var pi = 0; vals.forEach(function (v, i) { if (v > vals[pi]) pi = i; });
      ctx.fillStyle = "#fbbf24";
      ctx.beginPath(); ctx.arc(x(pi), y(vals[pi]), 4, 0, 7); ctx.fill();
      ctx.font = "12px ui-monospace, monospace";
      ctx.fillText("peak 2437 MHz", x(pi) - 40, y(vals[pi]) - 10);
      // axis
      ctx.fillStyle = "#8ea3c3";
      ctx.fillText("2400 MHz", pad, H - 14);
      ctx.fillText("2450 MHz", (W - pad) / 2 - 20, H - 14);
      ctx.fillText("2500 MHz", W - pad - 58, H - 14);
      requestAnimationFrame(frame);
    }
    // Respect reduced-motion: draw one static frame.
    if (window.matchMedia && window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
      frame();
    } else {
      requestAnimationFrame(frame);
    }
  }

  // ── Flasher status ────────────────────────────────────────────────────────
  var btn = document.getElementById("installBtn");
  var statusEl = document.getElementById("flasherStatus");
  var bar = document.getElementById("flasherBar");
  var diagEl = document.getElementById("flasherDiag");
  function showDiag() { if (diagEl) diagEl.hidden = false; }
  // Web Serial is Chromium-desktop only. Say so plainly instead of a dead button.
  var hasSerial = "serial" in navigator;
  var isAndroid = /Android/i.test(navigator.userAgent || "");
  if (statusEl) {
    if (!hasSerial && !isAndroid) {
      statusEl.className = "status err";
      statusEl.textContent = "This browser can't talk to USB serial (no Web Serial). Open this page in Chrome or Edge on a computer, then click Install and pick your board's port.";
      showDiag();
    } else if (isAndroid && ("usb" in navigator)) {
      statusEl.textContent = "On Android, click Install and use the USB serial picker to choose your board (a USB-C OTG cable/adapter may be needed).";
    } else if (!window.isSecureContext) {
      statusEl.className = "status err";
      statusEl.textContent = "Web Serial needs a secure page (HTTPS or localhost).";
      showDiag();
    } else {
      statusEl.textContent = "Ready — plug in your ESP32, click Install, and choose its serial port. Detection happens right after you pick the port.";
    }
  }
  if (btn && statusEl) {
    btn.addEventListener("state-changed", function (ev) {
      var s = ev.detail.state;
      if (s === "installing") {
        var pct = ev.detail.message && ev.detail.message.percentage !== undefined ? ev.detail.message.percentage : null;
        if (pct !== null && bar) bar.style.width = pct + "%";
        statusEl.textContent = "Installing… " + (pct !== null ? pct + "%" : "");
      } else if (s === "installed") {
        if (bar) bar.style.width = "100%";
        statusEl.className = "status ok";
        statusEl.textContent = "Installed ✓ Unplug the board for 5 seconds, reconnect, then join the SpectraForge AP and open http://192.168.4.1";
      } else if (s === "error") {
        statusEl.className = "status err";
        statusEl.textContent = "Install failed: " + (ev.detail.message || "unknown error") + ". Work through the checklist below, then try again.";
        if (bar) bar.style.width = "0%";
        showDiag();
      } else if (s === "ready") {
        statusEl.textContent = "Ready — click Install and choose your serial port.";
      }
    });
  }

  // ── Scroll reveals ────────────────────────────────────────────────────────
  var reveals = document.querySelectorAll(".reveal");
  if ("IntersectionObserver" in window) {
    var io = new IntersectionObserver(function (entries) {
      entries.forEach(function (e) { if (e.isIntersecting) { e.target.classList.add("in"); io.unobserve(e.target); } });
    }, { threshold: 0.08 });
    reveals.forEach(function (el) { io.observe(el); });
  } else {
    reveals.forEach(function (el) { el.classList.add("in"); });
  }
})();
