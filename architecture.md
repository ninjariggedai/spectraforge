# SpectraForge website — architecture & design

## Stack
Static HTML/CSS/JS (no build step beyond copying assets), served as the
published static output. Firmware binaries live in `public/firmware/` and
are referenced by the esp-web-tools manifest at `public/manifest.json`.
Dev/preview serving: `python3 -m http.server` declared via
`runtime/dev-commands` on the project runtime port.

Pages (stable URLs): `/` landing + flasher, `/docs/` architecture &
features, `/wiring/` pin tables, `/downloads/` releases.

## Installable dashboard PWA (`/app/`)
Canonical dashboard sources live in `pwa/` (also synced into the firmware
SPIFFS webapp, where the same relative-path build works at the device root).
`tools/build_pwa.py` stamps `pwa/version.txt` into the service worker and
emits: the hosted copy at `public/app/` (GitHub Pages, HTTPS → installable,
auto-updating) and `downloads/SpectraForge-PWA.zip` for self-hosting.
The app resolves its board address as: `?device=` param (saved) → saved
setting → self when served by the board → `http://192.168.4.1`; API and
WebSocket calls are made against that base. Service worker: versioned
cache, network-first shell (updates land immediately when online),
background update checks on launch/hourly/visibility change, and a
"reload to update" toast (no silent mid-scan reloads). Browsers block
HTTPS pages from calling the plain-HTTP board (mixed content), so the
hosted copy cannot drive a board directly; the downloadable copy served
from `http://localhost` (secure context, http→http) is the functional
installable path, enabled by CORS + Private-Network-Access headers the
firmware now sends on every response.

## Design
- **Design Movement**: dark laboratory instrument aesthetic — spectrum-
  analyzer meets mission-control console.
- **Core Principles**: signal-first visuals (live animated spectrum),
  honest engineering tone, everything one click from flash.
- **Color Philosophy**: near-black RF-lab background, cyan signal trace
  (ownable brand color `#22d3ee`), amber peak markers.
- **Layout Paradigm**: full-width hero with animated spectrum canvas,
  then alternating instrument-panel sections; sticky minimal nav.
- **Signature Elements**: animated FFT bars, waterfall strip, dBm gridlines.
- **Interaction Philosophy**: controls feel like bench instruments —
  immediate feedback, monospace readouts.
- **Animation**: continuous spectrum sweep; scroll-triggered reveals.
- **Typography**: system sans for prose, ui-monospace for readouts/tables.
- **Brand Essence**: "Your pocket ESP32 becomes a three-radio SDR lab." —
  capable, honest, hacker-grade.
- **Brand Voice**: "Flash it. Scan it. See the invisible." / "Three radios. One board. No extra hardware."
- **Wordmark & Logo**: SF monogram in a rounded cyan-gradient tile over
  animated spectrum bars (matches device PWA icon).
- **Signature Brand Color**: spectrum cyan `#22d3ee`.
