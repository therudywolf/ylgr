#!/usr/bin/env python3
"""Check a Heltec V4.3 application or stage a strictly neutral release."""
import argparse
import hashlib
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import zipfile


ROOT = Path(__file__).resolve().parents[2]
HUB = ROOT / "MeshCoreTel-firmware"
BUILD = HUB / ".pio/build/heltec_v4_repeater_mqtt"
VERSION = "7.3.8"
NAME = f"ylgr-hub-v{VERSION}-heltec-v4.3"
BINARY = NAME + ".bin"
SOURCES = NAME + "-libraries.zip"


def check(ok, reason):
    if not ok:
        raise ValueError(reason)


def validate(data, *, local=False):
    check(500_000 < len(data) <= 0x640000, "application size")
    check(data[0] == 0xE9 and data[12:14] == b"\x09\x00" and data[23] == 1
          and data[32:36] == bytes.fromhex("3254cdab"), "ESP32-S3 application header")
    check(hashlib.sha256(data[:-32]).digest() == data[-32:], "appended image SHA-256")
    offset, checksum = 24, 0xEF
    check(0 < data[1] <= 16, "segment count")
    for _ in range(data[1]):
        check(offset + 8 < len(data) - 32, "segment header")
        size = struct.unpack_from("<I", data, offset + 4)[0]
        offset += 8
        check(0 < size < len(data) - offset - 32, "segment bounds")
        for value in data[offset:offset + size]:
            checksum ^= value
        offset += size
    check((offset // 16 + 1) * 16 + 32 == len(data) and checksum == data[-33],
          "segment checksum or trailing data")
    check(f"Ylgr v{VERSION} by RudyWolf".encode() in data.split(b"\0"), "firmware version")
    for marker in (f"Ylgr-RudyWolf/{VERSION}", "Heltec V4.3 Headless", "ylgr_https",
                   "ylgr/web-panel/v1", "CN=ylgr.local", "get web.fingerprint",
                   "get tx.state", "/api/ota", "web:setup password via USB", "Ylgr Repeater",
                   "YLGR_STORAGE HOLD %s", "/yh.ready", "/yh0.b", "/yh5.b"):
        check(marker.encode() in data, "missing hub marker: " + marker)
    for marker in (b"/api/health", b"/wolf_rep_v4", b"/yh7.b"):
        check((marker in data) == local, "unexpected board profile")
    forbidden = ["LORA_RF_KILL=1 active", "Ylgr by RudyWolf (Heltec V4)",
                 "password now: ", "myssid", "mypwd"]
    if not local:
        forbidden += ["C:\\Users\\", "C:/Users/", "/home/runner/", "/Users/"]
    for marker in forbidden:
        check(marker.encode() not in data, "unexpected profile or local build marker")
    # Parsers may contain literal PEM delimiters. Reject key material, including
    # RSA PKCS#1, EC SEC1 and PKCS#8 private-key records in binary form.
    for pattern in (rb"-----BEGIN (?:[A-Z0-9 ]+ )?PRIVATE KEY-----\s+[A-Za-z0-9+/]{20}",
                    rb"\x30\x82..\x02\x01\x00\x02\x82[\x01-\x10]",
                    rb"\x30(?:\x81)?.\x02\x01\x01\x04[\x20\x30\x42]",
                    rb"\x30\x82..\x02\x01\x00\x30.\x06[\x07\x09]\x2a\x86"):
        check(not re.search(pattern, data, re.S), "embedded private key")
    scripts = re.findall(rb"<script>([^\x00]*?)</script>", data, re.S)
    check(len(scripts) == 2, "web panel scripts")
    for script in scripts:
        subprocess.run(["node", "--check", "-"], input=script, check=True)
    print("local hub" if local else BINARY, len(data), hashlib.sha256(data).hexdigest())


def package(dest):
    check(not (ROOT / "ylgr.local.json").exists(), "use a clean checkout")
    check(not (HUB / "platformio.local.ini").exists(), "local build overrides")
    check(not (HUB / "src/helpers/mqtt/generated/WebPanelCert.h").exists(), "legacy key header")
    table = (BUILD / "partitions.bin").read_bytes()
    slots = [(address, size) for magic, kind, _, address, size in
             (struct.unpack_from("<HBBII", table, i) for i in range(0, len(table) - 31, 32))
             if magic == 0x50AA and kind == 0]
    check(slots == [(0x10000, 0x640000), (0x650000, 0x640000)], "unexpected app slots")
    image = (BUILD / "firmware.bin").read_bytes()
    validate(image)
    dest.mkdir(parents=True, exist_ok=False)
    (dest / BINARY).write_bytes(image)
    for name in ("NOTICE", "LICENSE", "THIRD_PARTY_NOTICES.md"):
        shutil.copyfile(ROOT / name, dest / name)
    for name in ("HUB-SETUP.md", "HUB-STORAGE.md"):
        shutil.copyfile(ROOT / "docs" / name, dest / name)
    with zipfile.ZipFile(dest / "LICENSES.zip", "x", zipfile.ZIP_DEFLATED) as z:
        for path in sorted((ROOT / "LICENSES").glob("*.txt")):
            z.write(path, "LICENSES/" + path.name)
    subprocess.run([sys.executable, "-IB", str(Path(__file__).with_name("hub_sources.py")),
                    str(dest / SOURCES)], check=True)
    checksums = "".join(hashlib.sha256(p.read_bytes()).hexdigest() + "  " + p.name + "\n"
                        for p in sorted(dest.iterdir()))
    (dest / "SHA256SUMS").write_bytes(checksums.encode("ascii"))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--check", type=Path, help="Validate a single downloaded application")
    action.add_argument("--check-local", type=Path, help="Verify a local board profile without packaging")
    action.add_argument("--package", type=Path, help="Create a release folder in a clean checkout")
    args = parser.parse_args()
    if args.check:
        validate(args.check.read_bytes())
    elif args.check_local:
        validate(args.check_local.read_bytes(), local=True)
    else:
        package(args.package)
