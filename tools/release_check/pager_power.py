#!/usr/bin/env python3
"""Compile selected pager v9 power paths against a virtual clock and board."""
import argparse
from hashlib import sha256
from pathlib import Path
import re
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
PAGER = HERE.parents[1] / "overlays/pager/examples/companion_radio"
WORKING_PAGER = HERE.parents[1] / "MeshCore/examples/companion_radio"
BASE = "3b023c16216cfb0cb754016d76703bf73a497e0bfe2d79a00a35d87e04c7a3fe"
CURRENT = "15bf2fe2ba26edca7e5ab551da0cccb27cd755d407af34af7beecc2f95e3b708"


def extract(pager=PAGER):
    ui = (pager / "ui-new/UITask.cpp").read_text(encoding="utf-8")
    header = (pager / "ui-new/UITask.h").read_text(encoding="utf-8")
    main = (pager / "main.cpp").read_text(encoding="utf-8")

    def section(source, start, end):
        if source.count(start) != 1 or source.count(end) != 1 or source.index(start) >= source.index(end):
            raise ValueError(f"review pager anchors {start!r} .. {end!r}")
        return source[source.index(start):source.index(end)] + "\n"

    parts = {
        "power": section(ui, "static ylgr::Profile g_profile", "static bool g_scr_loaded")
                 + section(ui, "static bool g_pwr_charger", "#ifdef PIN_STATUS_LED\n#define LED_ON_MILLIS"),
        "members": section(header, "  unsigned long ui_started_at,", "  int next_backlight_btn_check")
                   + section(header, "  bool isDisplayOn() const", "  bool isButtonPressed() const"),
        "boot": section(ui, "  ui_started_at = millis();", "  _alert_expiry = 0;\n\n  splash =")
                + section(ui, "\n  setProfileBle(g_profile", "  msg_preview = nullptr;\n  setCurrScreen(splash)"),
        "tick": section(ui, "  // Auto-sleep BLE", "  // \"На USB всегда\":"),
        "buttons": section(ui, "void UITask::manualBleToggle()", "char UITask::handleLongPress("),
        "sleep": section(main, "#if defined(ESP32) && defined(CONFIG_IDF_TARGET_ESP32S3) &&",
                         "#ifdef ENABLE_WIFI_INTERFACE\n  if (wifi_enabled)"),
    }
    # Pin only the exercised fragments. Review both boundaries and stubs on changes.
    digest = sha256("\0".join(parts.values()).encode()).hexdigest()
    if digest not in (BASE, CURRENT):
        raise ValueError(f"pager power source changed, review host coverage ({digest})")
    return parts, digest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--working-pager", action="store_true", help="read the current MeshCore checkout")
    args = parser.parse_args()
    pager = WORKING_PAGER if args.working_pager else PAGER
    parts, digest = extract(pager)
    flags = ["-DYLGR_WIFI_GATES"] if args.working_pager or digest == CURRENT else []
    with tempfile.TemporaryDirectory(prefix="ylgr-power-") as directory:
        work = Path(directory)
        for name, code in parts.items():
            # ESP32 long and millis() are 32-bit even on an LP64 build host.
            code = code.replace("unsigned long", "uint32_t").replace("(long)", "(int32_t)")
            code = re.sub(r"(\d)UL\b", r"\1U", code)
            (work / f"{name}.inc").write_text(code, encoding="utf-8")
        exe = work / "pager_power"
        subprocess.run(["g++", "-std=c++17", "-Wall", "-Wextra", "-no-pie",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", str(work),
                        *flags, "-I", str(pager / "ui-new"), str(HERE / "pager_power.cpp"),
                        "-o", str(exe)], check=True, timeout=30)
        subprocess.run([str(exe)], check=True, timeout=5)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        sys.exit(f"FAIL {exc}")
