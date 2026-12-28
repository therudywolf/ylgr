#!/usr/bin/env python3
"""Package the hub's LGPL sources from the same clean workspace as its public build."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import zipfile


ROOT = Path(__file__).resolve().parents[2]
ENV = "heltec_v4_repeater_mqtt"
DEPS = ROOT / "MeshCoreTel-firmware/.pio/libdeps" / ENV
PIO = Path.home() / ".platformio-ylgr"
FRAMEWORK = PIO / "packages/framework-arduinoespressif32"
TAG = "hub-v7.3.7"
URL = f"https://github.com/therudywolf/ylgr/tree/{TAG}"
ARDUINO_LIBS = ("FS", "Preferences", "SD", "SPI", "SPIFFS", "Update", "WiFi", "WiFiClientSecure", "Wire")
LIBS = {
    "Arduino_LPS22HB": "BARO.cpp",
    "AsyncElegantOTA": "Hash.h",
    "AsyncTCP": "AsyncTCP.cpp",
    "ESPAsyncWebServer": "WebServer.cpp",
    "MicroNMEA": "MicroNMEA.cpp",
}
UNSAFE_CONTENT = re.compile(
    rb"\x00|-----BEGIN [A-Z ]*PRIVATE KEY-----|\b[A-Z]:[\\/]|/(?:home|Users|mnt)/"
    rb"|\b(?:password|passwd|ssid|mqtt_pass|wifi_key|token)\s*=\s*['\"][^'\"]", re.I
)

README = f"""# Ylgr {TAG} - library sources and relinking

The matching application, upstream revision, patch series and build scripts
are at {URL}. See THIRD_PARTY_NOTICES.md there for attribution.
The library licences apply independently of the application licence.
See LICENSES/ and the notices in the source files. manifest.json lists
the installed versions. Run `sha256sum -c SHA256SUMS` here after extraction.

1. Use a clean Linux environment with Git and Python 3.12. Run these commands
   in a fresh directory with network access for the upstream and tool packages.

       git clone --branch {TAG} --depth 1 https://github.com/therudywolf/ylgr.git
       cd ylgr
       python -m pip install platformio==6.1.19
       python scripts/sources.py restore repeater
       python scripts/build.py repeater --public

2. With the tool packages installed, overlay the contents of framework/
   onto ~/.platformio-ylgr/packages/framework-arduinoespressif32/ and those
   of libdeps/ onto MeshCoreTel-firmware/.pio/libdeps/{ENV}/.
   Preserve the SDK and package manager files. If a dependency range has
   resolved differently, pin the corresponding lib_deps entry to the version
   in manifest.json and repeat the initial build before overlaying the files.
   AsyncTCP can be pinned explicitly
   under esp32_ota in MeshCoreTel-firmware/platformio.ini.
   AsyncElegantOTA is in the tagged upstream tree under arch/esp32/.
   Its LGPL file Hash.h is also included here. Apply changes to that file
   in both the upstream tree and the installed library.

3. Edit the installed library sources as desired. Remove only the generated
   MeshCoreTel-firmware/.pio/build/{ENV}/ directory and run
   `python scripts/build.py repeater --public` again to compile and relink.
   The new application is in that directory as firmware.bin. Build dates
   and other dependencies can vary. This procedure does not flash a device.
"""


def read(path):
    if path.resolve() != path or not path.is_file():
        raise ValueError(f"Expected a regular file: {path.name}")
    data = path.read_bytes()
    if not data or UNSAFE_CONTENT.search(data):
        raise ValueError(f"Unexpected content: {path.name}")
    return data


def version(path):
    value = json.loads(read(path))["version"]
    if not re.fullmatch(r"[0-9][0-9a-zA-Z.+_-]*", value):
        raise ValueError(f"Invalid package version in {path.name}")
    return value


def sources(files, source, dest, required):
    # Only the flat source directories used by these packages. Never copy a
    # whole PlatformIO directory, package cache, generated output or example.
    if source.resolve() != source or not (source / required).is_file():
        raise ValueError(f"Missing source directory or entry point: {dest}/{required}")
    for path in source.iterdir():
        if path.is_dir() and dest == "framework/cores/esp32" and path.name in ("apps", "libb64"):
            continue
        if re.search(r"secret|credential|config|generated|private_key|local_settings", path.name, re.I):
            raise ValueError(f"Unexpected configuration in {dest}: {path.name}")
        if path.name not in ("LICENSE", "AUTHORS") and not re.fullmatch(r"[\w-]+\.(?:c|cpp|h|hpp)", path.name):
            raise ValueError(f"Unexpected source entry in {dest}: {path.name}")
        files[f"{dest}/{path.name}"] = read(path)


def library(files, root, dest, required):
    props = read(root / "library.properties")
    release = source_version(props, b"version=", dest)
    files[f"{dest}/library.properties"] = props
    if (root / "library.json").exists():
        if version(root / "library.json") != release:
            raise ValueError(f"Conflicting versions for {dest}")
        files[f"{dest}/library.json"] = read(root / "library.json")
    if root.name == "AsyncElegantOTA":
        files[f"{dest}/src/Hash.h"] = read(root / "src/Hash.h")
    else:
        sources(files, root / "src", f"{dest}/src", required)
    return release


def source_version(data, prefix, name):
    match = re.search(rb"(?m)^" + prefix + rb"(\d+\.\d+\.\d+)\s*$", data)
    if not match:
        raise ValueError(f"Invalid source version for {name}")
    return match[1].decode("ascii")


def collect():
    files = {"README.md": README.encode()}
    for name in ("LGPL-2.1", "LGPL-3.0", "GPL-3.0", "Apache-2.0", "libb64"):
        files[f"LICENSES/{name}.txt"] = read(ROOT / f"LICENSES/{name}.txt")
    core = FRAMEWORK / "cores/esp32"
    sources(files, core, "framework/cores/esp32", "Arduino.h")
    sources(files, core / "libb64", "framework/cores/esp32/libb64", "cencode.c")
    files["framework/cores/esp32/apps/sntp/sntp.h"] = read(core / "apps/sntp/sntp.h")
    arduino = source_version(files["framework/cores/esp32/core_version.h"],
                             b"#define ARDUINO_ESP32_GIT_DESC ", "Arduino-ESP32")
    manifest = {
        "application": URL,
        "environment": ENV,
        "espressif32": version(PIO / "platforms/espressif32/platform.json"),
        "toolchain-xtensa-esp32s3": version(PIO / "packages/toolchain-xtensa-esp32s3/package.json"),
        "framework-arduinoespressif32": version(FRAMEWORK / "package.json"),
        "Arduino-ESP32": arduino,
        "framework/libraries": {},
        "libdeps": {},
    }
    for name in ARDUINO_LIBS:
        root = FRAMEWORK / "libraries" / name
        manifest["framework/libraries"][name] = library(files, root, f"framework/libraries/{name}", name + ".h")
    for name, required in LIBS.items():
        root = DEPS / name
        manifest["libdeps"][name] = library(files, root, f"libdeps/{name}", required)
        license_file = "LICENSE.txt" if name == "Arduino_LPS22HB" else "LICENSE"
        files[f"libdeps/{name}/{license_file}"] = read(root / license_file)
    files["manifest.json"] = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode()
    files["SHA256SUMS"] = "".join(
        f"{hashlib.sha256(data).hexdigest()}  {name}\n" for name, data in sorted(files.items())
    ).encode()
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, metavar="OUTPUT.zip")
    args = parser.parse_args()
    try:
        files = collect()
        with zipfile.ZipFile(args.output, "x") as archive:
            for name, data in sorted(files.items()):
                archive.writestr(zipfile.ZipInfo(name), data, compress_type=zipfile.ZIP_DEFLATED)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    print(f"Packaged {len(files)} entries in {args.output.name}")


if __name__ == "__main__":
    main()
