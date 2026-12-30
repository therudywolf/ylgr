#!/usr/bin/env python3
"""
Static checks of the ylgr repository: CI and the git hooks run them, nothing here needs the upstream clones.

  python scripts/check.py                           # files and commit messages, as CI does
  python scripts/check.py --files-only              # files only (the pre-commit hook)
  python scripts/check.py --commit-msg FILE         # commit-msg hook: one commit message
  python scripts/check.py --pre-push REMOTE [URL]   # pre-push hook: git gives the refs to push on stdin

scripts/install_hooks.py sets up the commit-msg and pre-push hooks, .pre-commit-config.yaml the pre-commit one.

1. Text files in git hold no control characters (a "\\b" in a Python string once turned scripts\\build.py into
   scripts<BS>uild.py inside the docs).
2. No firmware images, flash dumps, files pulled out of a node (its key, settings, contacts) or local settings
   are tracked.
3. patches/sources.json agrees with the series on disk (number of patches per firmware).
4. The font header in overlays/pager/ is exactly what scripts/gen_cyrillic_font.py generates.
5. CHANGELOG.md has a section for the firmware versions in overlays/ (FIRMWARE_VERSION).
6. Relative links in the Markdown files point to files that exist.
7. No Co-authored-by or similar trailer (Co-developed-by, Assisted-by, Generated-by) and no robot emoji in the
   commit messages (every commit reachable from HEAD, every annotated tag), in tag names or in the text files:
   commits here have one author, and patches/ carries the commit messages of the firmware clones.
8. Only with ylgr.local.json (never in CI): no tracked file, file name, commit or tag message, tag name, author,
   committer or tagger mentions the private values from it, that is the hub key prefix, the board MACs and the
   "private_words" list (place names, people, node names you keep to yourself), also when a line break splits
   one or the file is in a Russian Windows code page; no file matches its "private_paths" (your own notes kept
   next to the repo), and the patches in patches/ come from its "commit_email".

Before a push (--pre-push) the commits and annotated tags about to be pushed go through 7 and 8, and so do the
names of the pushed branches and tags and everything the commits add, because a line or a file that a later
commit deletes stays in the history: added lines must also hold no control characters (1), added files must not
be forbidden ones (2). What the remote already has is not new; that is read from the remote itself (git
ls-remote), not from refs/remotes/, which go stale when a remote is pointed at another repository. The author,
committer and tagger must be "commit_email" (when it is set), gitleaks, when installed, scans the pushed commits,
merges included, and when the push sends the checked-out commit, all file checks run on the working tree too.
"""

import argparse
import collections
import fnmatch
import json
import os
import re
import secrets
import shutil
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
    r"|(^|/)(backups|releases|dist|snap_[^/]*)/|^(HANDOFF\.md|docs/STATUS\.md)$"
    r"|(^|/)\.env(?:\.(?!example$)[^/]*)?$|\.(key|pem|p12|pfx|kdbx)$|(^|/)id_(rsa|ed25519)"
    r"|(^|/)(secrets\.[^/]*|credentials[^/]*\.json)$",
    re.IGNORECASE,
)
FORBIDDEN_WHY = "must not be in git (images, flash dumps, node files and local settings stay local)"
CONTROL = re.compile(rb"[\x00-\x08\x0b\x0e-\x1f\x7f]")
# Trailers that credit someone or something besides the author. In a file only at the very start of a line: that
# is how patches/ keeps commit messages, while a diff line starts with a space, + or -. In a message also indented,
# quoted or in a list.
CREDIT = r"(co-authored-by|co-developed-by|assisted-by|generated-by)[ \t]*:"
TRAILER_IN_FILE = re.compile(r"^" + CREDIT, re.I | re.M)
TRAILER_IN_MESSAGE = re.compile(r"^[ \t>*-]*" + CREDIT, re.I)
ROBOT = "\U0001F916"   # robot face emoji, not wanted in commit messages
SCISSORS = "------------------------ >8 ------------------------"   # git commit -v: the diff below is not the message
AUTO_COMMENT = "#;@!$%^&|:"   # the characters git picks a comment character from when core.commentChar is "auto"
# The signature at the end of a signed tag is armor, not message text. Only a block that runs to the very end
# counts, so a marker line in the middle of a message does not hide what follows it.
SIGNATURE = re.compile(r"^-----BEGIN (PGP SIGNATURE|SSH SIGNATURE|SIGNED MESSAGE)-----\n(?:[A-Za-z]+: [^\n]*\n)*\n?"
                       r"(?:[A-Za-z0-9+/=]+\n)+-----END \1-----\n*\Z", re.M)
ZERO = re.compile(r"^0+$")
NL = "\n"
# git log whose output does not depend on log.showSignature, notes, colour settings or i18n.commitEncoding
LOG = ("-c", "core.quotePath=false", "log", "--no-show-signature", "--no-notes", "--no-color", "--encoding=UTF-8")
SHORT = 6   # private values shorter than this are not looked for in binary files: they turn up in random bytes
Private = collections.namedtuple("Private", "what pat size")   # size: length of the value
HINTS = {
    "commit": "Fix the commits, then push again: git commit --amend for the last one, git rebase -i for older ones.",
    "author": "Review the author and committer against commit_email. Preserve other contributors' attribution.",
    "tag": "Make the tag again: git tag -d NAME, then git tag -a NAME with a fixed message, and push it.",
    "ref": "Push under another name (git push REMOTE LOCAL:refs/heads/OTHER), or make the tag again under one.",
}

problems = []
hints = []
_private = None


def fail(msg, hint=None):
    problems.append(msg)
    if hint and hint not in hints:
        hints.append(hint)
    print(f"[FAIL] {msg}")


def git(*args, cwd=ROOT, check=True, raw=False, stdin=None):
    """stdout of a git command as text, or bytes with raw; with check=False None when git fails."""
    io = {"input": stdin} if stdin is not None else {"stdin": subprocess.DEVNULL}
    r = subprocess.run(["git", *args], cwd=cwd, capture_output=True, **io)
    if r.returncode != 0:
        if not check:
            return None
        sys.exit(f"[FATAL] git {' '.join(args)}: {r.stderr.decode('utf-8', 'replace').strip()}")
    return r.stdout if raw else r.stdout.decode("utf-8", "replace")


def tracked(untracked=True):
    """Files in git, by default plus new files git would pick up (untracked, not ignored): a leak is caught before
    the commit."""
    cmd = ["git", "-C", ROOT, "ls-files", "-z", "--cached"] + (["--others", "--exclude-standard"] if untracked else [])
    try:
        out = subprocess.run(cmd, capture_output=True, check=True).stdout
    except (OSError, subprocess.CalledProcessError) as e:
        err = getattr(e, "stderr", b"") or b""
        sys.exit(f"[FATAL] check.py needs git and a git checkout of the repo (git ls-files failed: "
                 f"{err.decode('utf-8', 'replace').strip() or e}). Clone the repository instead of unpacking a ZIP.")
    return [p.decode("utf-8") for p in out.split(b"\0") if p]


def read(rel):
    with open(os.path.join(ROOT, rel), "rb") as f:
        return f.read()


def is_binary_name(rel):
    return os.path.splitext(rel)[1].lower() in BINARY_EXT


def is_text(rel):
    return not is_binary_name(rel) and os.path.isfile(os.path.join(ROOT, rel))


def looks_utf16(data):
    return data[:2] in (b"\xff\xfe", b"\xfe\xff") or 0 < len(data) <= data.count(b"\0") * 4


def check_text(files):
    for rel in files:
        if not is_text(rel):
            continue
        data = read(rel)
        m = CONTROL.search(data)
        if m:
            line = data[:m.start()].count(b"\n") + 1
            what = "UTF-16 text, save it as UTF-8" if looks_utf16(data) else f"control character {m.group(0)!r}"
            fail(f"{rel}:{line}: {what}")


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
            fail(f"{rel}: {FORBIDDEN_WHY}")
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


def check_traces(files):
    """Credit trailers and the robot emoji that reached a file, e.g. a clone's commit message in patches/."""
    for rel in files:
        if not is_text(rel):
            continue
        text = read(rel).decode("utf-8", errors="replace")
        m = TRAILER_IN_FILE.search(text)
        if m:
            fail(f"{rel}:{text.count(NL, 0, m.start()) + 1}: {m.group(1)} trailer")
        pos = text.find(ROBOT)
        if pos >= 0:
            fail(f"{rel}:{text.count(NL, 0, pos) + 1}: robot emoji")


def private_patterns():
    """The private values of ylgr.local.json as patterns, read once. Spacing or a line break may split a value: the
    words of a private word, the bytes of the hub key prefix (also as 0x.. in a C array) and of a MAC."""
    global _private
    if _private is not None:
        return _private
    import _localcfg
    cfg = _localcfg.load()
    pats = []
    prefix = _localcfg.hub_prefix(cfg) if cfg else None
    if prefix:
        h = prefix.hex()
        pats.append(Private("hub key prefix", re.compile(r"[\s:,-]*".join(
            r"(?:0x)?" + h[i:i + 2] for i in range(0, 12, 2)), re.I), 12))
    pager, hub, never = _localcfg.board_macs(cfg) if cfg else (None, None, set())
    for mac in filter(None, [pager, hub, *sorted(never)]):
        pats.append(Private("board MAC", re.compile(r"[\s:.-]*".join(mac.split(":")), re.I), 12))
    words = (cfg.get("private_words") if cfg else None) or []
    if isinstance(words, str):
        words = [words]
    if not isinstance(words, list):
        sys.exit(f"[FATAL] {_localcfg.PATH}: private_words must be a list of words, e.g. [\"name\", \"two words\"]")
    short = 0
    for word in words:
        word = " ".join(str(word).split())
        if len(word) < 3:
            short += bool(word)
            continue
        pats.append(Private("private word", re.compile(re.escape(word).replace(r"\ ", r"\s+"), re.I), len(word)))
    if short:
        print(f"[WARN] ylgr.local.json: {short} private word(s) shorter than 3 characters, not looked for",
              file=sys.stderr)
    _private = pats
    return pats


def texts(data, binary=False):
    """The ways to read bytes when looking for private values: as UTF-8; text that is not UTF-8 also in the Russian
    code pages of Windows (cp1251, and cp866 of its console); text with zero bytes (UTF-16) also without them."""
    out = [data.decode("utf-8", "replace")]
    if binary:
        return out
    try:
        data.decode("utf-8")
    except UnicodeDecodeError:
        out += [data.decode("cp1251", "replace"), data.decode("cp866", "replace")]
    if b"\0" in data:
        out.append(data.replace(b"\0", b"").decode("utf-8", "replace"))
    return out


def private_hit(data, pats, binary=False):
    """(what, line number) of the first private value from ylgr.local.json in data (text, or bytes read in each way
    texts() knows), or None. In a binary file only values of SHORT characters or more count."""
    for text in ([data] if isinstance(data, str) else texts(data, binary)):
        for p in pats:
            if binary and p.size < SHORT:
                continue
            m = p.pat.search(text)
            if m:
                return p.what, text.count("\n", 0, m.start()) + 1
    return None


def name_hit(name, pats):
    """A private value in a file, branch or tag name, also with - _ / . between its words."""
    return private_hit(name, pats) or private_hit(re.sub(r"[-_/.]+", " ", name), pats)


def commit_email():
    import _localcfg
    return _localcfg.commit_email()


def check_private(files):
    pats = private_patterns()
    if not pats:
        print("[SKIP] no private values (ylgr.local.json): not checked")
        return
    for rel in files:
        hit = name_hit(rel, pats)
        if hit:
            fail(f"{rel}: {hit[0]} from ylgr.local.json in the file name")
        if os.path.isfile(os.path.join(ROOT, rel)):
            hit = private_hit(read(rel), pats, is_binary_name(rel))
            if hit:
                fail(f"{rel}:{hit[1]}: {hit[0]} from ylgr.local.json")


def check_patch_authors(files, email):
    """The series in patches/ come from your own commits in the clones: their From: is commit_email."""
    if not email:
        return
    for rel in files:
        if not (rel.startswith("patches/") and rel.endswith(".patch") and os.path.isfile(os.path.join(ROOT, rel))):
            continue
        head = read(rel)[:8192].decode("utf-8", errors="replace")
        m = re.search(r"^From: [^\n]*<([^>\n]*)>", head, re.M)
        if not m or m.group(1).strip().lower() != email:
            fail(f"{rel}: the patch author is not commit_email from ylgr.local.json (commit in the clone as that "
                 "address, e.g. git commit --amend --reset-author, then python scripts/sources.py save)")


def text_problems(line, trailer):
    """Credit trailer and robot emoji in a line of a message (trailer=TRAILER_IN_MESSAGE) or of a file
    (TRAILER_IN_FILE)."""
    found = []
    m = trailer.match(line)
    if m:
        found.append(f"{m.group(1)} trailer")
    if ROBOT in line:
        found.append("robot emoji")
    return found


def message_problems(lines, pats):
    """(line number, reason) for the (number, text) lines of one commit or tag message. Private values are looked up
    in the message as a whole, so a line break inside one does not hide it."""
    found = [(n, why) for n, line in lines for why in text_problems(line, TRAILER_IN_MESSAGE)]
    hit = private_hit("\n".join(line for _, line in lines), pats)
    if hit:
        found.append((lines[hit[1] - 1][0], f"{hit[0]} from ylgr.local.json"))
    return sorted(found)


def check_people(label, people, pats, email, hint):
    """people: (role, name, e-mail) of a commit or tag; email: the one address allowed, or None."""
    for role, who, mail in people:
        if ROBOT in who:
            fail(f"{label}: robot emoji in the {role}'s name", hint)
        hit = private_hit(who + "\n" + mail, pats)
        if hit:
            fail(f"{label}: the {role}'s name or address has a {hit[0]} from ylgr.local.json", hint)
        if email and mail != email:
            fail(f"{label}: {role} address does not match commit_email in ylgr.local.json", hint)


def check_name(label, name, pats, hint):
    """A branch or tag name: GitHub shows it to everyone."""
    if ROBOT in name:
        fail(f"{label}: robot emoji in the name", hint)
    hit = name_hit(name, pats)
    if hit:
        fail(f"{label}: the name has a {hit[0]} from ylgr.local.json", hint)


def commits(revs, cwd=ROOT):
    """(sha, author name, author e-mail, committer name, committer e-mail, message) of each commit git log lists."""
    out = git(*LOG, "-z", "--format=%H%n%an%n%ae%n%cn%n%ce%n%B", *revs, "--", cwd=cwd)
    for rec in out.split("\0"):
        rec = rec.lstrip("\n")
        if not rec:
            continue
        sha, an, ae, cn, ce, body = (rec.split("\n", 5) + [""] * 5)[:6]
        yield sha, an.strip(), ae.strip().lower(), cn.strip(), ce.strip().lower(), body


def tag_object(obj, cwd=ROOT):
    """(type of the tagged object, its sha, the tag's own name, tagger name, tagger e-mail, message without a
    signature) of an annotated tag object."""
    head, _, msg = git("cat-file", "tag", obj, cwd=cwd).partition("\n\n")
    fields = dict(line.split(" ", 1) for line in head.split("\n") if " " in line)
    m = re.match(r"(.*?)\s*<([^>\n]*)>", fields.get("tagger", ""))
    sig = SIGNATURE.search(msg)
    return (fields.get("type", ""), fields.get("object", ""), fields.get("tag", ""),
            m.group(1).strip() if m else "", m.group(2).strip().lower() if m else "",
            msg[:sig.start()] if sig else msg)


def numbered(text):
    """(number, line) pairs. A line ends at \\n only, as in git: str.splitlines would also split at U+2028 and
    other characters git keeps inside a line."""
    return list(enumerate((line.rstrip("\r") for line in text.lstrip("﻿").split("\n")), 1))


def check_commit(commit, pats, email):
    sha, an, ae, cn, ce, body = commit
    label = f"commit {sha[:12]}"
    for n, why in message_problems(numbered(body), pats):
        fail(f"{label}, message line {n}: {why}", "commit")
    check_people(label, [("author", an, ae), ("committer", cn, ce)], pats, email, "author")


def check_tag(name, obj, pats, email):
    """An annotated tag, and the tags inside it when it tags another tag. name: the ref name, which the caller
    checks; the name kept inside the tag object is checked here when it differs."""
    seen = set()
    while obj and obj not in seen:
        seen.add(obj)
        kind, target, own, tagger, mail, msg = tag_object(obj)
        label = f"tag {name}" if len(seen) == 1 else f"tag {name}, inner tag {own}"
        if own != name:
            check_name(f"{label} (named {own} inside)" if len(seen) == 1 else label, own, pats, "tag")
        for n, why in message_problems(numbered(msg), pats):
            fail(f"{label}, message line {n}: {why}", "tag")
        check_people(label, [("tagger", tagger, mail)], pats, email, "tag")
        if kind != "tag":
            break
        obj = target


def check_history():
    """Messages of the commits reachable from HEAD, names and messages of the tags (CI fetches the whole history)."""
    if git("rev-parse", "--verify", "-q", "HEAD", check=False) is None:
        return 0
    pats = private_patterns()
    n = 0
    for commit in commits(["HEAD"]):
        n += 1
        check_commit(commit, pats, None)
    for line in git("for-each-ref", "--format=%(objecttype) %(refname)", "refs/tags").split("\n"):
        kind, _, ref = line.partition(" ")
        if not ref:
            continue
        name = ref[len("refs/tags/"):]
        check_name(f"tag {name}", name, pats, "tag")
        if kind == "tag":
            check_tag(name, ref, pats, None)
    return n


def log_records(*args, raw=False):
    """(sha, what follows the commit's line) for each commit of git log, as text or (raw) bytes. The commits are
    split on a random marker line that no diff line can start with; a NUL in a file would break a split on NUL."""
    marker = "ylgr-" + secrets.token_hex(16) + "-"
    out = git(*LOG, f"--format={marker}%H", *args, raw=raw)
    if raw:
        parts = re.split(b"^" + re.escape(marker.encode()) + b"([0-9a-f]{40,64})$", out, flags=re.M)
        return [(sha.decode(), body) for sha, body in zip(parts[1::2], parts[2::2])]
    parts = re.split("^" + re.escape(marker) + "([0-9a-f]{40,64})$", out, flags=re.M)
    return list(zip(parts[1::2], parts[2::2]))


def check_added(revs, pats):
    """What the commits in revs add: a line or a file that a later commit deletes stays in the history. A merge
    counts with what it adds beyond all its parents (--cc); --text keeps files marked binary in view. Private
    values are looked up in all the lines a commit adds to a file at once, so a line break does not hide one."""
    local = private_paths()
    for sha, names in log_records("--root", "--name-only", "--cc", "--diff-filter=d", *revs, "--"):
        for rel in filter(None, (x.strip() for x in names.split("\n"))):
            if len(rel) > 1 and rel[0] == rel[-1] == '"':
                rel = rel[1:-1]                           # git quotes a name with a tab, quote or backslash
            label = f"commit {sha[:12]} adds {rel}"
            if FORBIDDEN.search(rel):
                fail(f"{label}: {FORBIDDEN_WHY}", "commit")
            elif any(_matches(rel, p) for p in local):
                fail(f"{label}: listed in private_paths of ylgr.local.json, must not be in git", "commit")
            hit = name_hit(rel, pats)
            if hit:
                fail(f"{label}: {hit[0]} from ylgr.local.json in the file name", "commit")
    for sha, diff in log_records("--root", "-p", "--cc", "--text", "--no-ext-diff", "--no-textconv", "--unified=0",
                                 "--src-prefix=a/", "--dst-prefix=b/", *revs, "--", raw=True):
        added, path, cols = {}, "?", 0
        for line in diff.split(b"\n"):
            if line.startswith((b"diff --git ", b"diff --cc ", b"diff --combined ")):
                path, cols = "?", 0
            elif not cols and line.startswith(b"+++ "):
                path = line[4:].rstrip(b"\r\t").decode("utf-8", "replace").strip('"')
                path = path[2:] if path.startswith("b/") else path
            elif line.startswith(b"@@"):
                cols = len(line) - len(line.lstrip(b"@")) - 1     # one +/- column per parent
            elif cols and line[:cols] == b"+" * cols:             # added against every parent
                added.setdefault(path, []).append(line[cols:])
        for path, lines in added.items():
            binary, reasons = is_binary_name(path), []
            for line in lines:
                reasons += text_problems(line.decode("utf-8", "replace"), TRAILER_IN_FILE)
                if not binary and CONTROL.search(line):
                    reasons.append("control character")
            hit = private_hit(b"\n".join(lines), pats, binary)
            if hit:
                reasons.append(f"{hit[0]} from ylgr.local.json")
            for why in dict.fromkeys(reasons):
                fail(f"commit {sha[:12]} adds to {path}: {why}", "commit")


def comment_prefix():
    """What git strips as a comment from a commit message in the repository being committed to; None for "auto".
    core.commentChar and core.commentString are one setting to git: the value it reads last wins."""
    out = git("config", "--get-regexp", r"^core\.comment(char|string)$", cwd=os.getcwd(), check=False) or ""
    found = [line for line in out.split("\n") if line.strip()]
    if not found:
        return "#"
    value = found[-1].partition(" ")[2].rstrip("\r")
    return None if value == "auto" else (value or "#")


def message_text(path):
    """A commit message file as text, in the encoding git keeps commit messages in (i18n.commitEncoding, UTF-8)."""
    with open(path, "rb") as f:
        raw = f.read()
    enc = (git("config", "--get", "i18n.commitEncoding", cwd=os.getcwd(), check=False) or "").strip() or "utf-8"
    try:
        return raw.decode(enc, errors="replace")
    except LookupError:
        return raw.decode("utf-8", errors="replace")


def commit_msg(path):
    """commit-msg hook: the message as git will store it. Left out are the diff of git commit -v and the comment
    block at the end of the text git opens in the editor; comment lines above it are checked, because git keeps
    them when the message comes from -m or -F."""
    lines, cc = numbered(message_text(path)), comment_prefix()
    for i, (_, line) in enumerate(lines):
        text = line.rstrip()
        lead = text[:-len(SCISSORS)].rstrip(" ") if text.endswith(" " + SCISSORS) else ""
        if lead and (lead == cc.rstrip(" ") if cc else len(lead) == 1 and lead in AUTO_COMMENT):
            lines, cc = lines[:i], cc or lead
            break
    if not cc:   # "auto" and no diff: git's own comment lines close the text it opens in the editor
        last = next((line for _, line in reversed(lines) if line.strip()), "")
        cc = last[0] if last and last[0] in AUTO_COMMENT else "#"
    end = len(lines)
    while end and (not lines[end - 1][1].strip() or lines[end - 1][1].startswith(cc)):
        end -= 1
    for n, why in message_problems(lines[:end], private_patterns()):
        fail(f"commit message line {n}: {why}")
    if problems:
        print("Commit stopped: fix the message and commit again.")
        return 1
    return 0


def cat_check(names):
    """{object name: (sha, type)} for the names that exist here; one git cat-file call for all of them."""
    names = list(dict.fromkeys(names))
    if not names:
        return {}
    out = git("cat-file", "--batch-check=%(objectname) %(objecttype)", stdin="".join(n + "\n" for n in names).encode())
    found = {}
    for name, line in zip(names, out.split("\n")):
        sha, _, kind = line.partition(" ")
        if kind and kind not in ("missing", "ambiguous"):
            found[name] = (sha, kind)
    return found


def remote_commits(url):
    """Commits the remote has under any of its refs (those that are here too), read from the remote itself; None
    when it cannot be listed. Not refs/remotes/<name>: those go stale, e.g. when the remote is pointed at a new
    repository, and trusting them would let the whole history out unchecked."""
    env = dict(os.environ, GIT_TERMINAL_PROMPT="0", GCM_INTERACTIVE="never")
    try:
        r = subprocess.run(["git", "ls-remote", url], cwd=ROOT, capture_output=True, stdin=subprocess.DEVNULL,
                           env=env, timeout=120)
    except (OSError, subprocess.SubprocessError):
        return None
    if r.returncode != 0:
        return None
    shas = {line.split("\t", 1)[0] for line in r.stdout.decode("utf-8", "replace").split("\n") if "\t" in line}
    return {sha for sha, _ in cat_check([s + "^{commit}" for s in sorted(shas)]).values()}


def independent(shas):
    """The commits of shas that are no ancestor of another one in it: the same exclusion with fewer arguments."""
    if len(shas) < 2:
        return sorted(shas)
    return git("merge-base", "--independent", *sorted(shas)).split()


def pre_push(remote, url, refs):
    """pre-push hook. refs: the lines git passes on stdin, '<local ref> <local sha> <remote ref> <remote sha>'."""
    pats, email = private_patterns(), commit_email()
    pushed = []                                        # (local sha, remote ref, remote sha)
    for line in refs:
        if not line.strip():
            continue
        parts = line.rstrip("\r").split(" ")         # ref names hold no spaces, but may hold U+00A0 and the like
        if len(parts) != 4:
            fail(f"pre-push: git passed a line that is not '<ref> <sha> <ref> <sha>': {line!r}")
        elif not ZERO.match(parts[1]):                 # a zero local sha: the ref is being deleted
            pushed.append(parts[1:])
    objs = cat_check([n for sha, _, old in pushed for n in (sha, sha + "^{commit}", old + "^{commit}")])
    tips, known, n_tags = [], set(), 0
    for sha, remote_ref, old in pushed:
        name = re.sub(r"^refs/(heads|tags)/", "", remote_ref)
        kind = {"refs/tags/": "tag", "refs/heads/": "branch"}.get(remote_ref[:len(remote_ref) - len(name)], "ref")
        check_name(f"{kind} {name}", name, pats, "ref")
        if objs.get(sha, ("", ""))[1] == "tag":
            n_tags += 1
            check_tag(name, sha, pats, email)
        if sha + "^{commit}" in objs:
            tips.append(objs[sha + "^{commit}"][0])
        if not ZERO.match(old) and old + "^{commit}" in objs:
            known.add(objs[old + "^{commit}"][0])      # the remote has it and everything below it
    tips = list(dict.fromkeys(tips))                   # one range for all refs: each commit is checked once
    revs = []
    if tips:
        listed = remote_commits(url)
        revs = tips + ["^" + sha for sha in independent(known | (listed or set()))]
        if listed is None:
            print("[WARN] Remote refs unavailable. Checking all commits beyond the advertised old tips.")
    new = list(commits(revs)) if revs else []
    for commit in new:
        check_commit(commit, pats, email)
    if new:
        check_added(revs, pats)
        scan_secrets(revs)
    in_commits, files = len(problems), []
    head = git("rev-parse", "--verify", "-q", "HEAD", check=False)
    if new and head and head.strip() in tips:          # the checked-out commit goes out: what CI will check
        files = tracked(untracked=False)
        file_checks(files)
    if problems:
        print(f"Push stopped: {len(problems)} problem(s).")
        for key in hints:
            print(HINTS[key])
        if len(problems) > in_commits:
            dirty = git("status", "--porcelain", "--untracked-files=no").strip()
            print("The file checks read the working tree" + (", which has uncommitted changes" if dirty else "") +
                  ": fix the files, commit and push again.")
        return 1
    print(f"OK: {len(new)} commit(s) and {n_tags} tag(s) to push" + (f", {len(files)} files" if files else ""))
    return 0


def scan_secrets(revs):
    """gitleaks over the commits about to be pushed, with the repository's rules (board MACs, local paths). A merge
    is read against its first parent: plain git log -p shows no diff for it, and what it adds would go unseen."""
    exe = shutil.which("gitleaks")
    if not exe:
        print("[WARN] gitleaks is not installed: the commits to push were not scanned for secrets here "
              "(CI scans the whole history after the push)")
        return
    r = subprocess.run([exe, "git", "--config", os.path.join(ROOT, ".gitleaks.toml"), "--redact", "--no-banner",
                        "--no-color", "--verbose", "--log-level", "warn",
                        "--log-opts", " ".join(["--diff-merges=first-parent", *revs]), "."],
                       cwd=ROOT, capture_output=True, stdin=subprocess.DEVNULL)
    if r.returncode != 0:
        out = (r.stdout + r.stderr).decode("utf-8", "replace").strip()
        fail(f"gitleaks: secrets or an error in the commits to push\n{out}", "commit")


def file_checks(files):
    check_text(files)
    check_forbidden(files)
    check_series()
    check_font()
    check_changelog()
    check_links(files)
    check_traces(files)
    check_private(files)
    check_patch_authors(files, commit_email())


def hook(fn, *args):
    """Report configuration and I/O failures without allowing a partial check."""
    try:
        return fn(*args)
    except SystemExit as e:
        if not isinstance(e.code, str):
            raise
        print(e.code, file=sys.stderr)
    except OSError as e:
        print(f"[FATAL] {e}", file=sys.stderr)
    print("Correct the problem and run the check again.", file=sys.stderr)
    return 1


def main(argv=None):
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(errors="backslashreplace")   # a Windows console code page must not break a hook
        except (AttributeError, ValueError):
            pass
    ap = argparse.ArgumentParser(description="Static checks of the ylgr repository (see the module docstring).")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--files-only", action="store_true", help="only the file checks, no commit messages "
                                                                "(pre-commit hook)")
    mode.add_argument("--commit-msg", metavar="FILE", help="check one commit message (commit-msg hook)")
    mode.add_argument("--pre-push", nargs="+", metavar="ARG",
                      help="REMOTE [URL]: check what is about to be pushed, refs on stdin (pre-push hook)")
    args = ap.parse_args(argv)
    if args.commit_msg:
        return hook(commit_msg, args.commit_msg)
    if args.pre_push:
        if sys.stdin is None or sys.stdin.isatty():
            print("--pre-push reads the refs to push from stdin, as git passes them to the pre-push hook")
            return 2
        refs = sys.stdin.buffer.read().decode("utf-8", "replace").split("\n")   # not the console code page
        return hook(pre_push, args.pre_push[0], args.pre_push[-1], refs)
    files = tracked()
    file_checks(files)
    before, n = len(problems), 0
    if not args.files_only:
        n = check_history()
    if problems:
        print(f"{len(problems)} problem(s)")
        if len(problems) > before:
            print("A commit or tag message changes only by rewriting it (git commit --amend, git rebase -i, a new "
                  "tag); once it is on GitHub, that takes a force-push.")
        return 1
    print(f"OK: {len(files)} tracked files" + ("" if args.files_only else f", {n} commit message(s)"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
