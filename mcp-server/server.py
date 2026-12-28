#!/usr/bin/env python3
"""
SpectraForge MCP server — exposes the ESP32 multi-radio SDR to any
MCP-capable AI client (Claude, Cursor, custom agents) over stdio JSON-RPC.

Tools mirror the on-device AI agent surface so a host-side agent and the
on-device agent behave identically:
  list_radios      — detected stock / CC1101 / nRF24 backends
  scan_band        — sweep a band, return peak/occupancy/classification
  classify_signal  — heuristic protocol classification at current tuning
  estimate_range   — log-distance RSSI → distance
  device_info      — firmware version, heap, uptime

Transport: the device serves REST at http://192.168.4.1 (AP) or its STA IP.
Set SPECTRAFORGE_URL to override. If the device is unreachable, scan tools
return a clear error instead of fabricated data.
"""
import json
import os
import sys
import urllib.request
import urllib.error
import urllib.parse

BASE = os.environ.get("SPECTRAFORGE_URL", "http://192.168.4.1").rstrip("/")


def http(method, path, body=None, timeout=30):
    # Form-encoded "body=<json>" is readable by every firmware release.
    data = urllib.parse.urlencode({"body": json.dumps(body)}).encode() if body is not None else None
    req = urllib.request.Request(
        BASE + path, data=data, method=method,
        headers={"Content-Type": "application/x-www-form-urlencoded"},
    )
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            return json.loads(r.read().decode())
    except Exception as e:  # device offline, AP not joined, etc.
        return {"error": f"device unreachable at {BASE}: {e}"}


def tool_list_radios(_args):
    return http("GET", "/api/radios")


def tool_scan_band(args):
    return http("POST", "/api/scan", {
        "radio": int(args.get("radio", 0)),
        "fMinMHz": float(args.get("fMinMHz", 2400)),
        "fMaxMHz": float(args.get("fMaxMHz", 2500)),
        "steps": int(args.get("steps", 96)),
    }, timeout=60)


def tool_classify(args):
    return http("POST", "/api/classify", {"radio": int(args.get("radio", 0))})


def tool_estimate_range(args):
    import math
    rssi = float(args.get("rssiDbm", -70))
    tx = float(args.get("txPowerDbm", 0))
    n = float(args.get("pathLossExp", 2.2))
    ref = -40.0  # dBm at 1 m, 2.4 GHz free space (Friis)
    pl = max(0.0, ref - (rssi - tx))
    return {"distanceM": 10 ** (pl / (10 * n)), "assumptions": f"log-distance, n={n}"}


def tool_device_info(_args):
    return http("GET", "/api/info")


TOOLS = {
    "list_radios": (tool_list_radios, "List detected radios (stock/CC1101/nRF24), bands, health.", {}),
    "scan_band": (tool_scan_band, "Sweep a frequency band; returns spectrum points + stats.",
                  {"radio": "0=stock 1=CC1101 2=nRF24", "fMinMHz": "number", "fMaxMHz": "number", "steps": "int ≤256"}),
    "classify_signal": (tool_classify, "Classify the signal at a radio's tuning.", {"radio": "0/1/2"}),
    "estimate_range": (tool_estimate_range, "RSSI → distance estimate (log-distance model).",
                       {"rssiDbm": "number", "txPowerDbm": "number", "pathLossExp": "number"}),
    "device_info": (tool_device_info, "Firmware version, chip, heap, uptime.", {}),
}


def handle(msg):
    method = msg.get("method", "")
    mid = msg.get("id")
    if method == "initialize":
        return {"jsonrpc": "2.0", "id": mid, "result": {
            "protocolVersion": "2024-11-05",
            "capabilities": {"tools": {}},
            "serverInfo": {"name": "spectraforge", "version": "1.0.0"}}}
    if method == "tools/list":
        return {"jsonrpc": "2.0", "id": mid, "result": {"tools": [
            {"name": n, "description": d,
             "inputSchema": {"type": "object", "properties": {
                 k: {"type": "string", "description": str(v)} for k, v in schema.items()}}}
            for n, (_f, d, schema) in TOOLS.items()]}}
    if method == "tools/call":
        params = msg.get("params", {})
        name = params.get("name", "")
        args = params.get("arguments", {}) or {}
        fn = TOOLS.get(name, (None,))[0]
        result = fn(args) if fn else {"error": f"unknown tool {name}"}
        return {"jsonrpc": "2.0", "id": mid, "result": {
            "content": [{"type": "text", "text": json.dumps(result)}]}}
    if method == "ping":
        return {"jsonrpc": "2.0", "id": mid, "result": {}}
    return {"jsonrpc": "2.0", "id": mid,
            "error": {"code": -32601, "message": f"method not found: {method}"}}


def main():
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            msg = json.loads(line)
        except json.JSONDecodeError:
            continue
        resp = handle(msg)
        if resp is not None and "id" in resp:
            print(json.dumps(resp), flush=True)


if __name__ == "__main__":
    main()
