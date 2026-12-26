# SpectraForge permanent website — requirements

Source: user request "Turn this into a permanent website" (2026-12-26) +
confirmed blueprint features.

## Product requirements
1. Permanent public website for SpectraForge (multi-radio SDR firmware for
   ESP32-WROOM-32E / ESP32-C3), replacing ephemeral preview URLs.
2. Landing page: project introduction, supported boards, stock-antenna /
   CC1101 / nRF24 capabilities, honest limitations.
3. Browser firmware flasher via esp-web-tools: auto-detects connected board
   (ESP32 vs ESP32-C3), flashes matching pre-compiled firmware incl. SPIFFS
   dashboard image.
4. Release downloads: firmware binaries + full source archive, versions,
   board details, flashing instructions.
5. Wiring guides: board-specific pin tables for CC1101 + nRF24 (WROOM VSPI,
   C3 FSPI), power notes.
6. Architecture/feature docs: imaging modes, device-hosted PWA dashboard,
   AI agents (on-device + MCP server), failover/redundancy behavior.
7. Safety/legal section: receive/transmit rules, lawful TX policy, limits.
8. Standalone installable dashboard PWA (separate download + hosted copy):
   anyone can install it to a home screen/desktop, point it at their board
   (default `http://192.168.4.1`), and it auto-updates via a service worker
   (background update check on launch/hourly, one-tap reload to apply).
   Canonical sources live in `pwa/`; `tools/build_pwa.py` stamps the
   version and emits `public/app/` (hosted, HTTPS-installable) plus a
   downloadable zip for self-hosting on `http://localhost` (a secure
   context that may also call the plain-HTTP board). Honest constraint:
   browsers block HTTPS pages from calling the HTTP board (mixed content),
   so the hosted copy is installable/auto-updating but the localhost copy
   (or the board-served page) is the fully functional path to a board.
   Firmware therefore sends CORS + Private-Network-Access headers.

## Constraints
- Static site (no server/database needed); firmware .bin files are static
  assets the flasher manifest references.
- Must work over HTTPS (Web Serial requirement) — published site is HTTPS.
- No fabricated claims: IQ-dump path is self-tested with fallback; TX is
  limited to lawful ISM/sub-GHz + 802.11 data frames.
