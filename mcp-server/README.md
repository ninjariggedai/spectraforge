# SpectraForge MCP server

Exposes your ESP32 SpectraForge radio to MCP-capable AI clients over stdio.

## Run

```bash
SPECTRAFORGE_URL=http://192.168.4.1 python3 server.py
```

Join the device AP (`SpectraForge` / `spectraforge`) first, or set
`SPECTRAFORGE_URL` to the device's STA IP.

## Client config (example)

```json
{
  "mcpServers": {
    "spectraforge": {
      "command": "python3",
      "args": ["server.py"],
      "env": { "SPECTRAFORGE_URL": "http://192.168.4.1" }
    }
  }
}
```

Tools: `list_radios`, `scan_band`, `classify_signal`, `estimate_range`, `device_info`.
