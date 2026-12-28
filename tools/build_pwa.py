#!/usr/bin/env python3
"""Build every copy of the dashboard from the one source in pwa/.

Outputs:
  public/app/                           hosted copy (GitHub Pages)
  firmware/data/webapp/                 copy stored on the board (SPIFFS image)
  public/downloads/SpectraForge-PWA.zip self-hosting download
and then mirrors public/ to the repository root, so the site is identical
whether Pages deploys from the Actions workflow or from the branch.

Usage: python3 tools/build_pwa.py [version]   (default: pwa/version.txt)
"""
import os
import shutil
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "pwa")
PUBLIC = os.path.join(ROOT, "public")
PUBLIC_APP = os.path.join(PUBLIC, "app")
DEVICE_APP = os.path.join(ROOT, "firmware", "data", "webapp")
ZIP = os.path.join(PUBLIC, "downloads", "SpectraForge-PWA.zip")

FILES = [
    "index.html", "install.html", "app.js", "styles.css",
    "manifest.webmanifest", "sw.js", "version.txt",
    "icon-192.png", "icon-512.png",
]


def build_into(dest, version, extra=()):
    shutil.rmtree(dest, ignore_errors=True)
    os.makedirs(dest)
    for name in FILES + list(extra):
        src, out = os.path.join(SRC, name), os.path.join(dest, name)
        if name == "version.txt":
            with open(out, "w") as f:
                f.write(version + "\n")
        elif name == "sw.js":
            with open(src) as f:
                text = f.read().replace("__SF_PWA_VERSION__", version)
            with open(out, "w") as f:
                f.write(text)
        else:
            shutil.copy2(src, out)


def main():
    if len(sys.argv) > 1:
        version = sys.argv[1].strip()
    else:
        with open(os.path.join(SRC, "version.txt")) as f:
            version = f.read().strip()

    build_into(PUBLIC_APP, version, ["README.md"])
    build_into(DEVICE_APP, version)  # README left out: flash space

    os.makedirs(os.path.dirname(ZIP), exist_ok=True)
    with zipfile.ZipFile(ZIP, "w") as z:
        for name in sorted(os.listdir(PUBLIC_APP)):
            # fixed timestamp: unchanged sources give an identical zip
            info = zipfile.ZipInfo(name, date_time=(2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            with open(os.path.join(PUBLIC_APP, name), "rb") as f:
                z.writestr(info, f.read())

    shutil.copytree(PUBLIC, ROOT, dirs_exist_ok=True)
    print(f"SpectraForge dashboard v{version}: hosted, device, zip and root copies written")


if __name__ == "__main__":
    main()
