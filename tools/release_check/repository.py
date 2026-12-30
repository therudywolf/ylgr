"""Offline regression checks for the publication rules. No user config or remotes."""
import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))

import check
import install_hooks


class PublicationChecks(unittest.TestCase):
    def test_device_files_stay_local(self):
        for name in ("board.local.json", "backup.BIN", "key.pem", "nested/.env.dev",
                     "backups/report.md", "releases/notes.md", "dist/NOTICE", "snap_day/receipt",
                     "identity/main", "contacts3", "nested/credentials-ci.json", "HANDOFF.md",
                     "docs/STATUS.md"):
            with self.subTest(name=name):
                self.assertRegex(name, check.FORBIDDEN)
        for name in ("ylgr.example.json", ".env.example", "docs/MESHCORETEL.md",
                     "docs/img/pager-home.gif", "scripts/check.py", "docs/releases.md"):
            with self.subTest(name=name):
                self.assertNotRegex(name, check.FORBIDDEN)

    def test_messages(self):
        self.assertFalse(check.message_problems(check.numbered("docs: note an update"), []))
        for prefix in ("", "  ", "> ", "- "):
            message = "title\n\n" + prefix + "Co-authored-by: example"
            self.assertEqual(check.message_problems(check.numbered(message), [])[0][0], 3)

    def test_private_values_use_fixture_only(self):
        cfg = {"private_words": ["sample valley"], "hub_pubkey_prefix": "AA00BB11CC22"}
        with mock.patch.object(check, "_private", None), mock.patch("_localcfg.load", return_value=cfg):
            patterns = check.private_patterns()
            self.assertTrue(check.name_hit("notes/sample-valley.txt", patterns))
            self.assertTrue(check.private_hit("SAMPLE\nvalley", patterns))
            self.assertTrue(check.private_hit(b"0xaa,0x00,0xbb,0x11,0xcc,0x22", patterns))
            self.assertFalse(check.private_hit(b"sample payload", patterns))

    def test_missing_remote_checks_from_advertised_tip(self):
        new, old = "1" * 40, "2" * 40
        row = f"refs/heads/main {new} refs/heads/main {old}"
        objects = {new: (new, "commit"), new + "^{commit}": (new, "commit"),
                   old + "^{commit}": (old, "commit")}
        with mock.patch.object(check, "private_patterns", return_value=[]), \
                mock.patch.object(check, "commit_email", return_value=None), \
                mock.patch.object(check, "remote_commits", return_value=None), \
                mock.patch.object(check, "cat_check", return_value=objects), \
                mock.patch.object(check, "commits", return_value=[]) as log, \
                mock.patch.object(check, "git", return_value=None), \
                contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(check.pre_push("origin", "offline", [row]), 0)
            log.assert_called_once_with([new, "^" + old])

    def test_existing_hook_survives_install_and_removal(self):
        with tempfile.TemporaryDirectory() as tmp:
            foreign = Path(tmp) / "commit-msg"
            foreign.write_text("# existing hook\n", encoding="utf-8")
            events = ("commit-msg", "pre-push")
            done, kept = install_hooks.write_files(tmp, "scripts/check.py", events)
            self.assertEqual(done, ["pre-push"])
            self.assertEqual(kept, [str(foreign)])
            install_hooks.remove_files(tmp, events)
            self.assertEqual(foreign.read_text(encoding="utf-8"), "# existing hook\n")
            self.assertFalse((Path(tmp) / "pre-push").exists())


if __name__ == "__main__":
    unittest.main()
