#!/usr/bin/env python3
"""Compile selected pager v9 power paths against a virtual clock and board."""
from hashlib import sha256
from pathlib import Path
import re
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
PAGER = HERE.parents[1] / "overlays/pager/examples/companion_radio"


def extract():
    ui = (PAGER / "ui-new/UITask.cpp").read_text(encoding="utf-8")
    header = (PAGER / "ui-new/UITask.h").read_text(encoding="utf-8")
    main = (PAGER / "main.cpp").read_text(encoding="utf-8")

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
    if digest != "09ce7dff0190b3de4a39d2cdaa0d1feea00f79577d7514a01bcb54c800c89b94":
        raise ValueError(f"pager power source changed, review host coverage ({digest})")
    return parts


def main():
    parts = extract()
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
                        "-I", str(PAGER / "ui-new"), str(HERE / "pager_power.cpp"),
                        "-o", str(exe)], check=True, timeout=30)
        subprocess.run([str(exe)], check=True, timeout=5)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        sys.exit(f"FAIL {exc}")
