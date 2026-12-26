# SpectraForge website — architecture & design

## Stack
Static HTML/CSS/JS (no build step beyond copying assets), served as the
published static output. Firmware binaries live in `public/firmware/` and
are referenced by the esp-web-tools manifest at `public/manifest.json`.
Dev/preview serving: `python3 -m http.server` declared via
`runtime/dev-commands` on the project runtime port.

Pages (stable URLs): `/` landing + flasher, `/docs/` architecture &
features, `/wiring/` pin tables, `/downloads/` releases.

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
