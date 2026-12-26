#!/usr/bin/env python3
"""Build the SpectraForge installable dashboard PWA.

Canonical sources live in pwa/. This script stamps pwa/version.txt into
the service worker (so each release gets a fresh cache) and emits:

  public/app/                          hosted, HTTPS-installable copy
                                       (deployed by GitHub Pages)
  public/downloads/SpectraForge-PWA.zip downloadable copy for self-hosting
                                       on http://localhost (secure context,
                                       may call the plain-HTTP board)
  downloads/SpectraForge-PWA.zip       mirror for the root downloads page

The downloadable zip's index.html is rewritten to install.html (the
board-address picker + install help) so unzipping and serving the folder
lands users on the right first screen. Hosted copy keeps index.html as
the dashboard with install.html one click away.

Usage:
  python3 tools/build_pwa.py            # uses pwa/version.txt
  python3 tools/build_pwa.py 1.1.0      # stamp a specific version
"""
import hashlib
import os
import shutil
import sys
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "pwa")
PUBLIC_APP = os.path.join(ROOT, "public", "app")
PUBLIC_DL = os.path.join(ROOT, "public", "downloads", "SpectraForge-PWA.zip")
ROOT_DL = os.path.join(ROOT, "downloads", "SpectraForge-PWA.zip")
STAGING = os.path.join(ROOT, ".pwa-staging")

FILES = [
    "index.html", "install.html", "app.js", "styles.css",
    "manifest.webmanifest", "sw.js", "version.txt",
    "icon-192.png", "icon-512.png", "README.md",
]


def read_version():
    if len(sys.argv) > 1:
        return sys.argv[1].strip()
    with open(os.path.join(SRC, "version.txt")) as f:
        return f.read().strip()


def stamp(text, version):
    return text.replace("__SF_PWA_VERSION__", version)


def build_into(dest, version, index_from_install=False):
    os.makedirs(dest, exist_ok=True)
    for name in FILES:
        src = os.path.join(SRC, name)
        out_name = "index.html" if (index_from_install and name == "install.html") else name
        if index_from_install and name == "index.html":
            continue  # replaced by install.html below
        if name.endswith((".js", ".txt")):
            with open(src) as f:
                content = stamp(f.read(), version)
            with open(os.path.join(dest, out_name), "w") as f:
                f.write(content)
        else:
            shutil.copy2(src, os.path.join(dest, out_name))
    if index_from_install:
        # Dashboard stays reachable as app.html inside the zip.
        shutil.copy2(os.path.join(SRC, "index.html"), os.path.join(dest, "app.html"))


def make_zip(staging, zip_path):
    os.makedirs(os.path.dirname(zip_path), exist_ok=True)
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED) as z:
        for name in sorted(os.listdir(staging)):
            z.write(os.path.join(staging, name), arcname=name)


def main():
    version = read_version()
    # Hosted copy (dashboard at the root of /app/).
    if os.path.isdir(PUBLIC_APP):
        shutil.rmtree(PUBLIC_APP)
    build_into(PUBLIC_APP, version, index_from_install=False)

    # Downloadable copy (install.html becomes the entry page).
    if os.path.isdir(STAGING):
        shutil.rmtree(STAGING)
    build_into(STAGING, version, index_from_install=True)
    make_zip(STAGING, PUBLIC_DL)
    shutil.copy2(PUBLIC_DL, ROOT_DL)
    shutil.rmtree(STAGING)

    print(f"SpectraForge PWA v{version}")
    for p in (PUBLIC_APP, PUBLIC_DL, ROOT_DL):
        if os.path.isdir(p):
            print(f"  hosted: {p}")
        else:
            h = hashlib.md5(open(p, "rb").read()).hexdigest()
            print(f"  zip:    {p} ({os.path.getsize(p)} bytes, md5 {h})")
    # Sanity: stamped version present, placeholder gone.
    sw = open(os.path.join(PUBLIC_APP, "sw.js")).read()
    assert "__SF_PWA_VERSION__" not in sw, "version placeholder leaked into sw.js"
    assert f'"{version}"' in sw or version in sw, "version stamp missing in sw.js"
    print("OK — placeholder stamped, hosted copy + zip written.")


if __name__ == "__main__":
    main()
