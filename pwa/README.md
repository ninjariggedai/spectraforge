# SpectraForge Dashboard PWA

The SpectraForge multi-radio SDR dashboard as a standalone, installable
Progressive Web App. Install it once on your phone or computer, join your
board's Wi-Fi (`SpectraForge`, password `spectraforge`), and control your
ESP32-WROOM-32E / ESP32-C3 from your home screen.

## Install in 30 seconds

You need Python 3 (or any static file server) on the machine you browse from:

```bash
unzip SpectraForge-PWA.zip
cd SpectraForge-PWA
python3 -m http.server 8000
```

Then open **http://localhost:8000** in Chrome or Edge:

1. The page asks which board to talk to. Default is `http://192.168.4.1` —
   just click **Save board address** (or set your board's own address).
2. Click **Install SpectraForge** (or use the browser menu:
   *Install app / Add to Home screen*). On iPhone/iPad use
   *Share → Add to Home Screen*.
3. Join the board Wi-Fi and open the installed app. Live spectrum,
   waterfall, imaging, settings and OTA all work.

`http://localhost` counts as a secure context in browsers, which is what
allows the install prompt **and** allows this copy to call your board over
plain HTTP. The hosted copy on GitHub Pages is installable too, but
browsers block HTTPS pages from calling the board's HTTP address — this
downloadable copy is the fully functional one.

## Automatic updates

The app updates itself. A service worker caches the dashboard shell and
checks for a new version on launch, at least hourly while open, and whenever
the app comes back to the foreground. When an update is ready the app shows
a one-tap **“Reload to update”** prompt (it never reloads mid-scan); if you
ignore it, the new version simply applies on your next launch. To update a
self-hosted copy, download the new zip and replace the folder — installed
apps pick it up automatically, no reinstall needed.

## Files

| File | Purpose |
| --- | --- |
| `index.html`, `app.js`, `styles.css` | The dashboard itself |
| `install.html` | Board-address picker + install help (the zip opens here) |
| `manifest.webmanifest`, icons | PWA install metadata |
| `sw.js`, `version.txt` | Auto-update machinery (stamped at build time) |

The same sources are served by the ESP32 firmware from SPIFFS for the
on-device dashboard; this package is the standalone, installable edition.
