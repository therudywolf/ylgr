#!/usr/bin/env python3
"""Exercise real pager UI deadlines and, when available, the USB status publisher."""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def extract(pager):
    ui = (pager / "ui-new/UITask.cpp").read_text(encoding="utf-8")

    def part(start, end):
        if ui.count(start) != 1:
            raise ValueError(f"review UI start {start!r}")
        i = ui.index(start)
        j = ui.index(end, i + len(start))
        body = ui[i:j].replace("unsigned long", "uint32_t")
        return re.sub(r"(\d)UL\b", r"\1U", body) + "\n"

    return {
        "rescue.inc": part("void UITask::loop() {", "  char c = 0;") + "}\n"
                      + part("char UITask::handleLongPress(", "char UITask::handleDoubleClick("),
        "timeout.inc": part("static const uint16_t kScrSecs", "static uint8_t g_scr_idx")
                       + part("static unsigned long wolfAutoOffMs()", "\n}\n") + "}\n",
        "screen.inc": part("    if (home && ((HomeScreen *)home)->isCoverageWalkActive()) {", "\n#endif"),
        "battery.inc": part("#ifdef AUTO_SHUTDOWN_MILLIVOLTS\n  if (", "\n#endif") + "#endif\n",
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--working-pager", action="store_true", help="use the MeshCore working tree")
    args = parser.parse_args()
    pager = ROOT / ("MeshCore" if args.working_pager else "overlays/pager") / "examples/companion_radio"
    parts = extract(pager)
    with tempfile.TemporaryDirectory(prefix="ylgr-runtime-") as directory:
        work = Path(directory)
        for name, body in parts.items():
            (work / name).write_text(body, encoding="utf-8")
        tests = ["pager_runtime"]
        if args.working_pager or (pager / "YlgrUsbReady.h").is_file():
            tests.append("pager_usb")
        for test in tests:
            exe = work / test
            subprocess.run(["g++", "-std=c++11", "-Wall", "-Wextra", "-Werror", "-no-pie",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-I", work, "-I", pager, HERE / (test + ".cpp"), "-o", exe],
                           check=True, timeout=30)
            subprocess.run([exe], check=True, timeout=5)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        sys.exit(f"FAIL {exc}")
