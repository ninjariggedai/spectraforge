# SpectraForge

ESP32-WROOM-32E / ESP32-C3 multi-radio firmware, dashboard and web flasher.

| Folder | What it is |
|---|---|
| `firmware/` | Firmware source (`src/`, `platformio.ini`) and built binaries |
| `pwa/` | **The one dashboard source.** Edit here only |
| `public/` | Website deployed to GitHub Pages (mirrored to the repo root) |
| `mcp-server/` | Host-side MCP server |

After changing `pwa/` or `public/`, run `python3 tools/build_pwa.py`.
GitHub Actions rebuilds the firmware and the on-board dashboard image.
