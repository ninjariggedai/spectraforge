#!/usr/bin/env python3
"""Copy PlatformIO outputs to the files the web flasher and downloads page serve."""
import os
import shutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, "firmware", ".pio", "build")
OUTPUTS = {
    "esp32-wroom32e-bootloader.bin": ("esp32-wroom32e", "bootloader.bin"),
    "esp32-wroom32e.bin": ("esp32-wroom32e", "firmware.bin"),
    "esp32-c3-bootloader.bin": ("esp32-c3", "bootloader.bin"),
    "esp32-c3.bin": ("esp32-c3", "firmware.bin"),
    "partitions.bin": ("esp32-wroom32e", "partitions.bin"),
    "spiffs.bin": ("esp32-wroom32e", "spiffs.bin"),
}

for name, (env, built) in OUTPUTS.items():
    src = os.path.join(BUILD, env, built)
    for dest in ("public/firmware", "firmware"):
        shutil.copy2(src, os.path.join(ROOT, dest, name))  # fails loudly if a build output is missing
    print(f"{name}: {os.path.getsize(src)} bytes")
