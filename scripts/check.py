#!/usr/bin/env python3
"""
Static checks of the ylgr repository: CI and the pre-commit hook run them, nothing here needs the upstream clones.

  python scripts/check.py

1. Text files in git hold no control characters (a "\\b" in a Python string once turned scripts\\build.py into
   scripts<BS>uild.py inside the docs).
2. No firmware images, flash dumps, files pulled out of a node (its key, settings, contacts) or local settings
   are tracked.
3. patches/sources.json agrees with the series on disk (number of patches per firmware).
4. The font header in overlays/pager/ is exactly what scripts/gen_cyrillic_font.py generates.
5. CHANGELOG.md has a section for the firmware versions in overlays/ (FIRMWARE_VERSION).
6. Relative links in the Markdown files point to files that exist.
7. Only with ylgr.local.json (never in CI): no tracked file mentions the private values from it, that is the hub
   key prefix, the board MACs and the "private_words" list (place names, people, node names you keep to yourself),
   and no file matches its "private_paths" (your own notes kept next to the repo).
"""

import fnmatch
import json
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "scripts"))

BINARY_EXT = {".png", ".jpg", ".jpeg", ".gif", ".ico", ".bin", ".pdf", ".ttf", ".otf", ".woff", ".woff2"}
FORBIDDEN = re.compile(
    r"(^|/)[^/]*\.local\.json$"                                   # settings of your own boards
    r"|\.(bin|elf|hex|img|zip)$"                                  # firmware images and flash dumps
    r"|(^|/)(_main\.id|prefs\.json|contacts3|channels2|wolf_boot\.txt|wolf_rep_v4)$|(^|/)identity/"  # node SPIFFS files
)
CONTROL = re.compile(rb"[\x00-\x08\x0b\x0e-\x1f\x7f]")

problems = []


def fail(msg):
    problems.append(msg)
    print(f"[FAIL] {msg}")


def tracked():
    """Files in git plus new files git would pick up (untracked, not ignored): a leak is caught before the commit."""
    try:
        out = subprocess.run(["git", "-C", ROOT, "ls-files", "-z", "--cached", "--others", "--exclude-standard"],
                             capture_output=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError) as e:
        err = getattr(e, "stderr", b"") or b""
        sys.exit(f"[FATAL] check.py needs git and a git checkout of the repo (git ls-files failed: "
                 f"{err.decode('utf-8', 'replace').strip() or e}). Clone the repository instead of unpacking a ZIP.")
    return [p.decode("utf-8") for p in out.split(b"\0") if p]


def read(rel):
    with open(os.path.join(ROOT, rel), "rb") as f:
        return f.read()


def check_text(files):
    for rel in files:
        if os.path.splitext(rel)[1].lower() in BINARY_EXT or not os.path.isfile(os.path.join(ROOT, rel)):
            continue
        data = read(rel)
        # form feed (\x0c) is legal in C sources and patches of upstream code
        m = CONTROL.search(data.replace(b"\x0c", b""))
        if m:
            line = data[:m.start()].count(b"\n") + 1
            fail(f"{rel}:{line}: control character {m.group(0)!r}")


def private_paths():
    """Glob patterns from "private_paths" in ylgr.local.json: a pattern matches the path, its file name, or
    (with a trailing /) a folder and everything in it."""
    import _localcfg
    items = _localcfg.load().get("private_paths") or []
    if isinstance(items, str):
        items = [items]
    return [str(p).strip() for p in items if str(p).strip()]


def _matches(rel, pattern):
    if pattern.endswith("/"):
        return rel.startswith(pattern) or ("/" + pattern) in ("/" + rel)
    return fnmatch.fnmatch(rel, pattern) or fnmatch.fnmatch(os.path.basename(rel), pattern)


def check_forbidden(files):
    local = private_paths()
    for rel in files:
        if FORBIDDEN.search(rel):
            fail(f"{rel}: must not be in git (images, flash dumps, node files and local settings stay local)")
        elif any(_matches(rel, p) for p in local):
            fail(f"{rel}: listed in private_paths of ylgr.local.json, must not be in git")


def check_series():
    with open(os.path.join(ROOT, "patches", "sources.json"), encoding="utf-8") as f:
        manifest = json.load(f)
    for name, fw in manifest.items():
        d = os.path.join(ROOT, "patches", name)
        n = len([p for p in os.listdir(d) if p.endswith(".patch")]) if os.path.isdir(d) else 0
        if n != fw.get("commits"):
            fail(f"patches/{name}/: {n} patch(es), sources.json says {fw.get('commits')}")
        for key in ("upstream", "base", "branch", "tree"):
            if not fw.get(key):
                fail(f"patches/sources.json: {name}.{key} is empty")


def check_font():
    import gen_cyrillic_font as gen
    ref = os.path.join(ROOT, "overlays", "pager", "src", "helpers", "ui", "CyrillicFont5x7.h")
    if not os.path.isfile(ref):
        fail("overlays/pager/src/helpers/ui/CyrillicFont5x7.h is missing")
        return
    with tempfile.TemporaryDirectory() as tmp:
        out = os.path.join(tmp, "CyrillicFont5x7.h")
        devnull = open(os.devnull, "w", encoding="utf-8")
        old, sys.stdout = sys.stdout, devnull
        try:
            gen.generate_header(out)
        finally:
            sys.stdout = old
            devnull.close()
        with open(out, "rb") as f:
            generated = f.read()
    if generated != read(os.path.relpath(ref, ROOT)):
        fail("CyrillicFont5x7.h differs from scripts/gen_cyrillic_font.py output: edit the generator, then regenerate")


def check_changelog():
    try:
        log = read("CHANGELOG.md").decode("utf-8")
    except FileNotFoundError:
        fail("CHANGELOG.md is missing")
        return
    for label, ini in (("Pager", "overlays/pager/variants/heltec_v4/platformio.ini"),
                       ("Hub", "overlays/repeater/variants/eastmesh_mqtt/platformio.ini")):
        try:
            m = re.search(r"FIRMWARE_VERSION='\"Ylgr v([0-9.]+)", read(ini).decode("utf-8"))
        except FileNotFoundError:
            fail(f"{ini} is missing")
            continue
        if not m:
            fail(f"{ini}: no FIRMWARE_VERSION 'Ylgr vX.Y.Z'")
        elif not re.search(rf"^## {label} v{re.escape(m.group(1))}\b", log, re.M):
            fail(f"CHANGELOG.md: no '## {label} v{m.group(1)}' section for the version in {ini}")


def check_links(files):
    link = re.compile(r"\]\(([^)\s]+)\)")
    for rel in files:
        if not rel.endswith(".md"):
            continue
        text = read(rel).decode("utf-8", errors="replace")
        text = re.sub(r"```.*?```", "", text, flags=re.S)
        for target in link.findall(text):
            if re.match(r"^[a-z]+:", target) or target.startswith("#"):
                continue
            path = target.split("#")[0]
            if not path:
                continue
            full = os.path.normpath(os.path.join(ROOT, os.path.dirname(rel), path))
            if not os.path.exists(full):
                fail(f"{rel}: broken link {target}")


def private_patterns():
    import _localcfg
    cfg = _localcfg.load()
    if not cfg:
        return []
    pats = []
    prefix = _localcfg.hub_prefix(cfg)
    if prefix:
        h = prefix.hex()
        pats.append(("hub key prefix", re.compile(re.escape(h), re.I)))
        pats.append(("hub key prefix", re.compile(r"0x" + r",\s*0x".join(h[i:i + 2] for i in range(0, 12, 2)), re.I)))
        pats.append(("hub key prefix", re.compile(r"[\s:]?".join(h[i:i + 2] for i in range(0, 12, 2)), re.I)))
    pager, hub, never = _localcfg.board_macs(cfg)
    for mac in filter(None, [pager, hub, *never]):
        pats.append(("board MAC", re.compile(re.escape(mac).replace(":", "[:-]?"), re.I)))
    for word in cfg.get("private_words") or []:
        if word and len(str(word)) >= 3:
            pats.append(("private word", re.compile(re.escape(str(word)), re.I)))
    return pats


def check_private(files):
    pats = private_patterns()
    if not pats:
        print("[SKIP] no ylgr.local.json: private values not checked")
        return
    for rel in files:
        if not os.path.isfile(os.path.join(ROOT, rel)):
            continue
        text = read(rel).decode("utf-8", errors="replace")
        for what, pat in pats:
            m = pat.search(text)
            if m:
                line = text[:m.start()].count("\n") + 1
                fail(f"{rel}:{line}: {what} from ylgr.local.json")
                break


def main():
    files = tracked()
    check_text(files)
    check_forbidden(files)
    check_series()
    check_font()
    check_changelog()
    check_links(files)
    check_private(files)
    if problems:
        print(f"{len(problems)} problem(s)")
        return 1
    print(f"OK: {len(files)} tracked files")
    return 0


if __name__ == "__main__":
    sys.exit(main())
