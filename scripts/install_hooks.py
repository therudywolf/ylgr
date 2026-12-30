#!/usr/bin/env python3
"""
Local git hooks of this repository: scripts/check.py on every commit message and before every push.

  python scripts/install_hooks.py            # install, or update after Python moved
  python scripts/install_hooks.py --remove   # take them out again

commit-msg  scripts/check.py --commit-msg: no Co-authored-by or similar trailer, no robot emoji and, with
            ylgr.local.json, none of its private values. Also set up in the firmware clones from
            patches/sources.json that exist: their commit messages end up in patches/. git revert -e,
            git cherry-pick -e and git am commit without this hook: pre-push and CI check what they bring in.
pre-push    scripts/check.py --pre-push: the same for each commit and annotated tag about to be pushed, for the
            names of the pushed branches and tags and for the lines and files the commits add; their author,
            committer and tagger against "commit_email" from ylgr.local.json (if set); gitleaks over the pushed
            commits (if gitleaks is installed); and, when the push sends the checked-out commit, the file checks
            of scripts/check.py.

The hooks are config-based (hook.<name>.command and hook.<name>.event in the repository's own config, git 2.54
or newer): they run in addition to the hooks directory, so a core.hooksPath of your own keeps working. A copy of
each also goes into the repository's own .git/hooks, for a git without config-based hooks that reads that folder
(an older git with no core.hooksPath, e.g. the git of WSL); where the config hook runs, the copy does nothing. A
git that runs neither (an older git with a core.hooksPath, as the own git of a GUI client may be) checks nothing:
commit and push with git 2.54+. With an older git, or with --files, only the files are written, and never into a
core.hooksPath folder: that one serves other repositories too.

A hook runs the scripts/check.py of the checkout it fires in. When that one has no such mode (an old commit is
checked out), the hook lets the commit or push through with a warning. When there is no check.py at all, or no
Python it was set up with (Python moved, or a Windows Python seen from WSL), it stops them and says so.

Run it again after `python scripts/sources.py restore` (new clones) and after Python moved.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "scripts"))
MARK = "ylgr hook, written by scripts/install_hooks.py"
FLAGS = {"commit-msg": "--commit-msg", "pre-push": "--pre-push"}
CALLS = {"commit-msg": "--commit-msg \"$1\"` from your commit-msg hook",
         "pre-push": "--pre-push \"$@\"` from your pre-push hook"}


def git(repo, *args, check=True):
    r = subprocess.run(["git", "-C", repo, *args], capture_output=True)
    out = r.stdout.decode("utf-8", "replace")
    if check and r.returncode != 0:
        sys.exit(f"[FATAL] git {' '.join(args)} in {repo}: {r.stderr.decode('utf-8', 'replace').strip()}")
    return r.returncode, out


def targets():
    """(label, repository, check.py relative to its top, hook events) for this repo and the clones present."""
    out = [("ylgr", ROOT, "scripts/check.py", ("commit-msg", "pre-push"))]
    with open(os.path.join(ROOT, "patches", "sources.json"), encoding="utf-8") as f:
        for fw in json.load(f).values():
            repo = os.path.join(ROOT, fw["dir"])
            if os.path.exists(os.path.join(repo, ".git")):
                out.append((fw["dir"], repo, "../scripts/check.py", ("commit-msg",)))
    return out


def sh_quote(text):
    return "'" + text.replace("'", "'\\''") + "'"


def command(check, event):
    """Shell line for a hook. Git appends the hook's own arguments to it, so the call of check.py comes last."""
    py, flag = sh_quote(sys.executable.replace("\\", "/")), FLAGS[event]
    return (f"py={py}; c={check}; "
            f"[ -x \"$py\" ] || {{ echo \"ylgr hooks: no $py here (Python moved, or a git under WSL):"
            f" run python scripts/install_hooks.py again\" >&2; exit 1; }}; "
            f"[ -f \"$c\" ] || {{ echo \"ylgr hooks: no $c here (an old commit, or a clone moved out of ylgr);"
            f" check the checkout and reinstall the hooks\" >&2; exit 1; }}; "
            f"grep -q -e {flag} \"$c\" || {{ echo \"ylgr hooks: $c of this checkout has no {flag},"
            f" not checked\" >&2; exit 0; }}; "
            f"\"$py\" \"$c\" {flag}")


def name(event):
    return f"ylgr-{event}"


def file_text(check, event):
    """A hook file. It stands down where git runs the config hook of the same event, so nothing runs twice."""
    return (f"#!/bin/sh\n# {MARK}\n"
            f"# Where git runs hook.{name(event)} from the config (git 2.54+), this file does nothing.\n"
            f"git hook list {event} </dev/null 2>/dev/null | grep -qx '{name(event)}' && exit 0\n"
            f"{command(check, event)} \"$@\"\n")


def install_config(repo, check, events):
    """Config-based hooks; False when this git does not run them (older than 2.54)."""
    for event in events:
        git(repo, "config", "--local", "--replace-all", f"hook.{name(event)}.command", command(check, event))
        git(repo, "config", "--local", "--replace-all", f"hook.{name(event)}.event", event)
        rc, listed = git(repo, "hook", "list", event, check=False)
        if rc != 0 or name(event) not in listed.split():
            return False
    return True


def remove_config(repo, events):
    for event in events:
        git(repo, "config", "--local", "--remove-section", f"hook.{name(event)}", check=False)


def own_hooks_dir(repo):
    """The repository's own hooks folder: .git/hooks, shared by all its worktrees."""
    common = git(repo, "rev-parse", "--git-common-dir")[1].strip()
    return os.path.join(common if os.path.isabs(common) else os.path.join(repo, common), "hooks")


def hooks_path(repo):
    """core.hooksPath, or None: then git runs the hook files in own_hooks_dir()."""
    rc, path = git(repo, "config", "--get", "core.hooksPath", check=False)
    return path.strip() if rc == 0 and path.strip() else None


def ours(path):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return MARK in f.read()
    except FileNotFoundError:
        return False


def write_files(d, check, events):
    """Hook files in folder d, except where a file that is not ours is in the way: (events written, paths left)."""
    os.makedirs(d, exist_ok=True)
    done, foreign = [], []
    for event in events:
        path = os.path.join(d, event)
        if os.path.exists(path) and not ours(path):
            foreign.append(path)
            continue
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(file_text(check, event))
        os.chmod(path, 0o755)
        done.append(event)
    return done, foreign


def remove_files(d, events):
    for event in events:
        path = os.path.join(d, event)
        if ours(path):
            os.remove(path)


def main():
    ap = argparse.ArgumentParser(description="Set up the git hooks of ylgr (see the module docstring).")
    ap.add_argument("--remove", action="store_true", help="remove the hooks from the repository and the clones")
    ap.add_argument("--files", action="store_true", help="only hook files in .git/hooks, no config-based hooks")
    args = ap.parse_args()
    failed = False
    for label, repo, check, events in targets():
        own = own_hooks_dir(repo)
        if args.remove:
            remove_config(repo, events)
            remove_files(own, events)
            print(f"[OK] {label}: hooks removed")
            continue
        if not args.files and install_config(repo, check, events):
            done, foreign = write_files(own, check, events)
            for path in foreign:
                print(f"[INFO] {label}: {path} is not ours: a git without config-based hooks runs that one instead")
            print(f"[OK] {label}: {', '.join(events)} (config: hook.ylgr-*"
                  + ("; copies in .git/hooks for an older git)" if done else ")"))
            continue
        if not args.files:
            remove_config(repo, events)         # this git does not run them
        if hooks_path(repo):
            why = "--files was given" if args.files else "this git has no config-based hooks (git 2.54+)"
            calls = " and ".join(f"`python {check} {CALLS[e]}" for e in events)
            print(f"[SKIP] {label}: {why}, and core.hooksPath points to a folder of yours: no hook files written "
                  f"there. Call {calls}" + (", or run this without --files." if args.files else ", or update git."))
            failed = True
            continue
        done, foreign = write_files(own, check, events)
        for path in foreign:
            print(f"[SKIP] {label}: {path} is not ours, left as it is; call "
                  f"`python {check} {CALLS[os.path.basename(path)]}")
        remove_config(repo, done)               # the hook files take over from them
        if done:
            print(f"[OK] {label}: {', '.join(done)} (files in the hooks directory)")
        if len(done) < len(events):
            failed = True
    if not args.remove:
        import _localcfg
        if not _localcfg.commit_email():
            print("[INFO] no commit_email in ylgr.local.json: pre-push does not check who authored the commits")
        if not shutil.which("gitleaks"):
            print("[INFO] gitleaks is not installed: pre-push skips the secret scan, CI still runs it")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
