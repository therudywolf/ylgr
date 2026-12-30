#!/usr/bin/env python3
"""Exercise the ESP32 pager's BLE driver with a virtual 32-bit clock."""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def source(suffix, working):
    relative = f"src/helpers/esp32/SerialBLEInterface.{suffix}"
    path = ROOT / ("MeshCore" if working else "overlays/pager") / relative
    if working or path.is_file():
        return path.read_text(encoding="utf-8")
    # Unmodified upstream files may be absent from an exported overlay.
    return subprocess.check_output(
        ["git", "-C", str(ROOT / "MeshCore"), "show", f"HEAD:{relative}"],
        encoding="utf-8", timeout=10)


def section(text, start, end):
    if text.count(start) != 1 or text.count(end) != 1 or text.index(start) >= text.index(end):
        raise ValueError(f"review BLE driver anchors {start!r} .. {end!r}")
    return text[text.index(start):text.index(end)] + "\n"


def extract(working):
    header = source("h", working)
    cpp = source("cpp", working)
    # Expose the actual members, callbacks and constructor without SDK base classes.
    body = section(header, "  BLEServer *pServer;", "#if BLE_DEBUG_LOGGING")
    code = "struct SerialBLEInterface {\n" + body.replace(" override", "").replace("protected:", "public:")
    code += section(cpp, "#define ADVERT_RESTART_DELAY", "void SerialBLEInterface::begin(")
    code += section(cpp, "void SerialBLEInterface::onAuthenticationComplete(", "void SerialBLEInterface::onConnect(BLEServer* pServer) {")
    code += section(cpp, "void SerialBLEInterface::onDisconnect(", "void SerialBLEInterface::onWrite(")
    code += section(cpp, "void SerialBLEInterface::clearBuffers()", "bool SerialBLEInterface::isConnected()")
    # ESP32 unsigned long is 32 bits even when the host uses LP64.
    return re.sub(r"(\d)UL\b", r"\1U", code.replace("unsigned long", "uint32_t"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--working-pager", action="store_true", help="use the MeshCore working tree")
    args = parser.parse_args()
    code = extract(args.working_pager)
    with tempfile.TemporaryDirectory(prefix="ylgr-ble-") as directory:
        work = Path(directory)
        (work / "driver.inc").write_text(code, encoding="utf-8")
        exe = work / "pager_ble_driver"
        subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-Wno-unused-parameter",
                        "-no-pie", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", str(work), str(HERE / "pager_ble_driver.cpp"), "-o", str(exe)],
                       check=True, timeout=30)
        subprocess.run([str(exe)], check=True, timeout=5)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        sys.exit(f"FAIL {exc}")
