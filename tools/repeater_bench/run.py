#!/usr/bin/env python3
"""Build a temporary, offline test executable for the Ylgr repeater."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wsl", action="store_true", help="use g++ in Ubuntu on WSL")
    parser.add_argument("--sanitize", action="store_true", help="enable AddressSanitizer and UBSan")
    parser.add_argument("--filter", default="", help="only run case names containing this string")
    parser.add_argument("--with-rf-kill", action="store_true", help="also check the radio-disabled build")
    parser.add_argument("--report", metavar="FILE.html", help="write the offline dashboard for the complete run")
    args = parser.parse_args()
    if args.report and (args.filter or Path(args.report).suffix.lower() != ".html"):
        parser.error("--report requires an HTML path and a full run without --filter")
    bench = Path(__file__).resolve().parent
    root = bench.parents[1]
    if args.wsl:
        if os.name != "nt":
            parser.error("--wsl is a Windows launcher option")
        options = [a for a in sys.argv[1:] if a != "--wsl"]
        if args.report:
            dest = Path(args.report).resolve()
            unix_path = subprocess.check_output(["wsl", "-d", "Ubuntu", "--exec", "wslpath", "-a",
                                                 dest.as_posix()], text=True).strip()
            options = [unix_path if arg == args.report else
                       "--report=" + unix_path if arg.startswith("--report=") else arg
                       for arg in options]
        return subprocess.call(["wsl", "-d", "Ubuntu", "--exec", "python3", "-IB",
                                "tools/repeater_bench/run.py", *options], cwd=root)

    fw = root / "MeshCoreTel-firmware"
    src = fw / "src"
    if not (src / "Dispatcher.cpp").is_file():
        parser.error("Restore the local repeater clone first (scripts/sources.py restore repeater).")
    flags = [os.environ.get("CXX", "g++"), "-std=c++17", "-O1", "-g", "-Wall",
             "-Wno-sign-compare", "-Wno-reorder", "-pthread"]
    if args.sanitize:
        flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
    for folder in (bench / "relay_stubs", bench / "stubs", src, fw / "test/mocks",
                   fw / "examples/simple_repeater"):
        flags.append("-I" + str(folder))
    sources = [src / "Packet.cpp", src / "Dispatcher.cpp",
               src / "helpers/StaticPoolPacketManager.cpp",
               src / "helpers/radiolib/RadioLibWrappers.cpp"]
    suites = sorted(bench.glob("*.cpp"))
    env = dict(os.environ, UBSAN_OPTIONS="halt_on_error=1")
    results, timeline = [], []
    failed = False
    with tempfile.TemporaryDirectory(prefix="ylgr-repeater-") as tmp:
        exe = Path(tmp) / ("bench.exe" if os.name == "nt" else "bench")
        for kill in ([False, True] if args.with_rf_kill else [False]):
            print("RF-disabled logic" if kill else "Normal firmware logic", flush=True)
            cmd = flags + (["-DLORA_RF_KILL=1"] if kill else [])
            rc = subprocess.call([*cmd, *sources, *suites, "-o", exe], cwd=root)
            if rc:
                return rc
            proc = subprocess.run([exe, args.filter], env=env, cwd=root, stdout=subprocess.PIPE,
                                  stderr=subprocess.STDOUT, encoding="utf-8", errors="replace")
            for line in proc.stdout.splitlines():
                if line.startswith("TRACE\t"):
                    if not kill:
                        _, ms, event, wifi, https, health, mqtt, attempts = line.split("\t")
                        timeline.append(dict(ms=int(ms), event=event, wifi=wifi == "1", https=https == "1",
                                             health=health == "1", mqtt=mqtt == "1", attempts=int(attempts)))
                    continue
                print(line)
                if line.startswith(("PASS ", "FAIL ")):
                    results.append(dict(mode="rf_kill" if kill else "normal",
                                        name=line.split()[1], ok=line.startswith("PASS ")))
            if proc.returncode and (proc.returncode != 1 or " failed" in proc.stdout or "FAIL " not in proc.stdout):
                return proc.returncode
            failed |= proc.returncode != 0
    if args.report or (args.with_rf_kill and not args.filter):
        sys.path.insert(0, str(bench))
        from report import write_report
        report = Path(args.report) if args.report else bench / "out" / "report.html"
        if report.is_symlink() or report.parent.is_symlink():
            parser.error("Choose a report path without symbolic links")
        report.parent.mkdir(parents=True, exist_ok=True)
        write_report(report, results, timeline)
        print("Report:", report)
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
