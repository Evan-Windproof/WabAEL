#!/usr/bin/env python3
"""Persistence and trusted local-page workflows using a separate profile per test."""

import contextlib
import os
import pty
import re
import stat
import subprocess
import tempfile
import termios
import unittest
from pathlib import Path

from test_cli import BINARY, ENVIRONMENT, start_server
from test_tui import Session, set_size


class ProfileTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = start_server(cls)
        cls.url = f"http://127.0.0.1:{cls.server.server_port}"

    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="wabael-profile-")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.env = {
            **ENVIRONMENT, "HOME": str(self.root),
            **{f"XDG_{key.upper()}_HOME": str(self.root / key)
               for key in ("config", "data", "state")},
        }
        self.config = self.root / "config/wabael/config.ini"
        self.keys = self.config.with_name("keybindings.ini")
        self.history = self.root / "state/wabael/history.tsv"
        self.session = self.history.with_name("session.tsv")
        self.bookmarks = self.root / "data/wabael/bookmarks.tsv"

    def configure(self, text, path=None):
        path = path or self.config
        path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
        path.write_text(text, encoding="utf-8")
        return path

    def dump(self, target, *flags, env=None):
        return subprocess.run([BINARY, "--dump", *flags, target], env=env or self.env,
                              capture_output=True, text=True, timeout=10, check=False)

    @contextlib.contextmanager
    def terminal(self, target=None, *flags, term="xterm"):
        master, slave = pty.openpty()
        try:
            rows, columns = 19, 100
            set_size(slave, rows, columns)
            mode = termios.tcgetattr(slave)
            with subprocess.Popen(
                [BINARY, *flags, *([target] if target else [])], stdin=slave, stdout=slave,
                stderr=subprocess.PIPE, env={**self.env, "TERM": term, "LC_ALL": "C.UTF-8"},
            ) as process:
                try:
                    yield Session(master, slave, process, rows, columns)
                    errors = process.communicate(timeout=8)[1]
                    self.assertEqual(process.returncode, 0, errors)
                    self.assertEqual(errors, b"")
                    self.assertEqual(termios.tcgetattr(slave), mode)
                finally:
                    if process.poll() is None:
                        process.kill()
        finally:
            os.close(master)
            os.close(slave)

    def menu(self, page, label, occurrence=0):
        output = self.dump("wabael://" + page)
        self.assertEqual(output.returncode, 0, output.stderr)
        matches = re.findall(r"^ *" + re.escape(label) + r" \[(\d+)\]$", output.stdout, re.M)
        self.assertGreater(len(matches), occurrence, output.stdout)
        return int(matches[occurrence])

    def replace_input(self, ui, value):
        ui.key(b"\x15")
        ui.paste(value)
        ui.key(b"\r")

    def url_is(self, ui, url):
        ui.wait_screen(lambda scr: scr.line(1) == "URL: " + url)

    def test_defaults_xdg_validation_and_precedence(self):
        defaults = self.dump("wabael://settings")
        self.assertIn("Save history = false", defaults.stdout)
        self.assertIn("Foreground = #EEEFF1", defaults.stdout)
        self.assertEqual(list(self.root.iterdir()), [])
        fallback = self.root / ".config/wabael/config.ini"
        self.configure("[search]\nprovider = Local fallback\n", fallback)
        for invalid in ("relative", str(self.root / ".." / "unusable")):
            output = self.dump("wabael://home", env={**self.env, "XDG_CONFIG_HOME": invalid})
            self.assertIn("Local fallback", output.stdout)
        extra = self.configure(
            "[browser]\nmax_tabs = 5\nmax_tabs = -1\n[search]\nprovider = 自定义\n"
            "[theme]\nforeground = #AB1234\n[unrecognized]\npath = /nowhere\n",
            self.root / "alternate.ini",
        )
        effective = self.dump("wabael://settings", "--config", str(extra))
        self.assertIn("Maximum tabs = 5", effective.stdout)
        self.assertIn("Foreground = #AB1234", effective.stdout)
        self.assertIn("Search provider = 自定义", effective.stdout)
        self.assertIn("valid values retained", effective.stderr)
        original = extra.read_bytes()
        overridden = self.dump("wabael://home", "--config", str(extra), "--search-url",
                               self.url + "/browse/search?q={query}")
        self.assertIn("Custom search", overridden.stdout)
        self.assertEqual(original, extra.read_bytes())
        self.assertIn("DuckDuckGo Lite", self.dump("wabael://home", "--no-config").stdout)
        self.assertNotEqual(self.dump("wabael://home", "--no-config", "--config", str(extra)).returncode, 0)

    def test_settings_apply_save_cancel_home_and_keybindings(self):
        self.configure("# keep my comment\n[custom]\nextra = untouched\n")
        count = self.server.requests["/browse/reading"]
        with self.terminal() as ui:
            ui.key(b"S")
            ui.wait_text("WabAEL Settings")
            ui.open_number(self.menu("settings", "Homepage = wabael://home"))
            ui.wait_text("Homepage:")
            self.replace_input(ui, self.url + "/browse/reading")
            ui.wait_text("Setting staged")
            ui.open_number(self.menu("settings", "Cancel"))
            ui.wait_text("Unapplied changes discarded")
            ui.open_number(self.menu("settings", "Homepage = wabael://home"))
            self.replace_input(ui, self.url + "/browse/reading")
            ui.wait_text("Setting staged")
            ui.open_number(self.menu("settings", "Apply"))
            ui.wait_text("Settings applied for this session")
            self.assertNotIn("homepage", self.config.read_text())
            ui.open_number(self.menu("settings", "Save"))
            ui.wait_text("Settings saved")
            ui.open_number(self.menu("settings", "Edit keybinding"))
            ui.wait_text("Keybinding (action = Key, Key):")
            self.replace_input(ui, "address = t")
            ui.wait_text("Invalid, conflicting")
            ui.open_number(self.menu("settings", "Edit keybinding"))
            self.replace_input(ui, "address = u, F2")
            ui.wait_text("Local data updated")
            self.assertIn("u URL", ui.screen.text())
            ui.key(b"H")
            self.url_is(ui, self.url + "/browse/reading")
            ui.key(b"u")
            ui.wait_text("Enter Confirm")
            self.replace_input(ui, "wabael://about")
            ui.wait_text("About WabAEL")
            ui.key(b"q")

        self.assertGreater(self.server.requests["/browse/reading"], count)
        text = self.config.read_text()
        self.assertIn("# keep my comment", text)
        self.assertIn("extra = untouched", text)
        self.assertIn(self.url + "/browse/reading", text)
        self.assertEqual(stat.S_IMODE(self.config.stat().st_mode), 0o600)
        self.assertIn("address = u, F2", self.keys.read_text())
        with self.terminal(term="vt100") as ui:
            ui.wait_text("Reading fixture")
            ui.key(b"u")
            ui.wait_text("Enter Confirm")
            ui.key(b"\x1bq")

    def test_bookmarks_search_edit_duplicate_open_delete(self):
        title = "中文 bookmark"
        with self.terminal(self.url + "/browse/reading") as ui:
            ui.wait_text("Reading fixture")
            ui.key(b"\x04")
            ui.wait_text("Bookmark title:")
            self.replace_input(ui, title)
            ui.wait_text("Bookmark saved")
            ui.open_number(self.menu("bookmarks", "Edit category"))
            ui.wait_text("Bookmark category:")
            self.replace_input(ui, r"docs\research")
            ui.wait_text("Local data updated")
            ui.open_number(self.menu("bookmarks", "Edit URL"))
            self.replace_input(ui, self.url + "/plain")
            ui.wait_text("Local data updated")
            ui.open_number(self.menu("bookmarks", "Search records"))
            self.replace_input(ui, "none")
            ui.wait_text("0 matching records")
            ui.open_number(self.menu("bookmarks", "Search records"))
            self.replace_input(ui, "research")
            ui.wait_text("1 matching records")
            ui.key(b"\t\t\tT")
            self.url_is(ui, self.url + "/plain")
            ui.wait_text("Hello,")
            ui.key(b"\x04")
            ui.wait_text("Bookmark title:")
            self.replace_input(ui, "Edited bookmark")
            ui.wait_text("Bookmark saved")
            ui.key(b"q")
        self.assertEqual(len(self.bookmarks.read_text().splitlines()), 2)
        self.assertIn(r"docs\\research", self.bookmarks.read_text())
        with self.terminal("wabael://bookmarks") as ui:
            ui.wait_text("Edited bookmark")
            ui.open_number(self.menu("bookmarks", "Delete"))
            ui.wait_text("Delete this record? [y/N]")
            ui.key(b"n")
            ui.wait_screen(lambda scr: "Delete this record?" not in scr.text())
            self.assertIn("Edited bookmark", self.bookmarks.read_text())
            ui.open_number(self.menu("bookmarks", "Delete"))
            ui.key(b"y")
            ui.wait_text("0 matching records")
            ui.key(b"q")
        self.assertEqual(len(self.bookmarks.read_text().splitlines()), 1)

    def test_history_limits_and_concurrent_successful_navigation(self):
        self.configure("[privacy]\nsave_history = true\n[history]\nmax_entries = 2\n")
        self.assertEqual(self.dump(self.url + "/plain").returncode, 0)
        self.assertFalse(self.history.exists())
        with self.terminal(self.url + "/plain") as first, self.terminal(self.url + "/browse/reading") as second:
            first.wait_text("Hello,")
            second.wait_text("Reading fixture")
            first.key(b"q")
            second.key(b"q")
        saved = self.history.read_text()
        self.assertIn("/plain", saved)
        self.assertIn("/browse/reading", saved)
        target = self.url.replace("://", "://alice:secret@") + "/nav/site/d"
        with self.terminal(target) as ui:
            ui.wait_text("Page D")
            self.assertIn(self.url + "/nav/site/d", self.history.read_text())
            self.assertNotIn("alice", self.history.read_text())
            self.assertNotIn("secret", self.history.read_text())
            ui.open_address(self.url + "/browse/missing")
            ui.wait_text("HTTP status 404")
            ui.key(b"\x0c\x15")
            ui.paste("never submitted")
            ui.key(b"\x1bY")
            ui.wait_text("Browsing history")
            ui.open_number(self.menu("history", "Delete"))
            ui.wait_text("Delete this record? [y/N]")
            ui.key(b"y")
            ui.wait_text("Local data updated")
            ui.key(b"q")
        persisted = self.history.read_text()
        for denied in ("alice", "secret", "never submitted", "missing"):
            self.assertNotIn(denied, persisted)
        self.assertEqual(len(persisted.splitlines()), 2)
        self.assertEqual(stat.S_IMODE(self.history.stat().st_mode), 0o600)

    def test_session_lazy_restore_and_private_never_writes(self):
        self.configure("[browser]\nrestore_session = true\n[privacy]\nsave_session = true\nsave_history = true\n")
        with self.terminal(self.url + "/browse/reading") as ui:
            ui.wait_text("Reading fixture")
            ui.key(b"t")
            self.url_is(ui, "wabael://home")
            ui.open_address(self.url + "/plain")
            ui.wait_text("Hello,")
            ui.key(b"q")
        before = self.server.requests["/browse/reading"]
        with self.terminal() as ui:
            self.url_is(ui, self.url + "/plain")
            ui.wait_text("Hello,")
            self.assertEqual(self.server.requests["/browse/reading"], before)
            ui.key(b"{")
            ui.wait_text("Reading fixture")
            self.assertEqual(self.server.requests["/browse/reading"], before + 1)
            ui.key(b"q")

        listing = self.session.read_bytes()
        self.configure("WabAEL-bookmarks\t1\n1\t1\tSaved\thttp://example.org/\t\n", self.bookmarks)
        saved = {path: path.read_bytes() for path in (self.config, self.history, self.session, self.bookmarks)}
        with self.terminal(None, "--private") as ui:
            self.url_is(ui, "wabael://home")
            ui.wait_text("Private")
            ui.open_address(self.url + "/plain")
            ui.wait_text("Hello,")
            ui.key(b"\x04")
            ui.wait_text("Private mode: bookmarks are read-only")
            ui.key(b"B")
            ui.wait_text("Saved [3]")
            ui.open_number(self.menu("bookmarks", "Delete"))
            ui.wait_text("Private mode: local data is read-only")
            ui.key(b"S")
            ui.open_number(self.menu("settings", "Save"))
            ui.wait_text("Private mode: configuration is read-only")
            ui.key(b"q")
        self.assertEqual({path: path.read_bytes() for path in saved}, saved)
        self.assertFalse(self.keys.exists())

        with self.terminal(self.url + "/plain") as ui:
            self.url_is(ui, self.url + "/plain")
            ui.wait_text("Hello,")
            ui.key(b"q")
        self.assertNotEqual(self.session.read_bytes(), listing)
        self.session.write_text("broken\n")
        with self.terminal() as ui:
            self.url_is(ui, "wabael://home")
            ui.key(b"q")

    def test_internal_trust_and_confirmed_data_clear(self):
        self.configure("WabAEL-bookmarks\t1\n1\t1\tSafe\thttp://example.org/\t\n", self.bookmarks)
        self.configure("WabAEL-history\t1\n1\t1\tVisited\thttp://example.org/\t\n", self.history)
        original_bookmarks = self.bookmarks.read_bytes()
        count = self.server.requests.copy()
        with self.terminal("wabael://data") as ui:
            ui.wait_text("Browsing data")
            ui.open_number(self.menu("data", "Clear persistent history"))
            ui.wait_text("Clear persistent history? [y/N]")
            ui.key(b"y")
            ui.wait_text("Local data updated")
            self.assertFalse(self.history.exists())
            self.assertEqual(self.bookmarks.read_bytes(), original_bookmarks)
            ui.open_address("wabael://bogus?delete=yes")
            ui.wait_text("Unknown internal page")
            ui.key(b"q")
        self.assertEqual(self.server.requests, count)
        out = self.dump(self.url + "/browse/spoof")
        self.assertIn("Delete bookmarks", out.stdout)
        self.assertNotIn("wabael://", out.stdout)
        self.assertEqual(self.bookmarks.read_bytes(), original_bookmarks)

    def test_theme_preview_and_config_concurrent_edits(self):
        self.configure("# retained\n[browser]\nmax_tabs = 16\n")
        with self.terminal("wabael://settings") as first, self.terminal("wabael://settings") as second:
            first.wait_text("WabAEL Settings")
            second.wait_text("WabAEL Settings")
            first.open_number(self.menu("settings", "Foreground = #EEEFF1"))
            self.replace_input(first, "red")
            first.wait_text("Setting staged")
            first.key(b"g")
            first.wait_top(1)
            self.assertEqual(first.screen.styles("WabAEL Settings"), {(31, False)})
            second.open_number(self.menu("settings", "Maximum tabs = 16"))
            self.replace_input(second, "2")
            second.wait_text("Setting staged")
            first.open_number(self.menu("settings", "Save"))
            first.wait_text("Settings saved")
            second.open_number(self.menu("settings", "Save"))
            second.wait_text("Settings saved")
            first.key(b"q")
            second.key(b"q")

        self.assertIn("foreground = red", self.config.read_text())
        self.assertIn("max_tabs = 2", self.config.read_text())
        self.assertIn("# retained", self.config.read_text())
        with self.terminal() as ui:
            ui.wait_text("wabael://home")
            ui.key(b"tt")
            ui.wait_text("Tab limit reached")
            ui.key(b"q")

    def test_write_failure_preserves_file(self):
        original = "WabAEL-bookmarks\t1\n1\t1\tSafe\thttp://example.org/\t\n"
        self.configure(original, self.bookmarks)
        self.bookmarks.parent.chmod(0o500)
        try:
            with self.terminal("wabael://data") as ui:
                ui.wait_text("Browsing data")
                ui.open_number(self.menu("data", "Delete all bookmarks"))
                ui.key(b"y")
                ui.wait_text("Unable to update local data")
                ui.key(b"q")
            self.assertEqual(self.bookmarks.read_text(), original)
            self.assertFalse(any(self.bookmarks.parent.glob("*.tmp")))
        finally:
            self.bookmarks.parent.chmod(0o700)

    def test_storage_malformed_permissions_bounds_and_symlinks(self):
        self.configure("[browser]\nmax_tabs = 7\n" + ("x" * (256 * 1024)))
        output = self.dump("wabael://settings")
        self.assertIn("Maximum tabs = 16", output.stdout)
        self.assertIn("valid values retained", output.stderr)
        self.config.unlink()
        external = self.root / "external.ini"
        self.configure("[search]\nprovider = unsafe symlink\n", external)
        self.config.symlink_to(external)
        output = self.dump("wabael://home")
        self.assertNotIn("unsafe symlink", output.stdout)
        self.assertIn("valid values retained", output.stderr)
        self.configure("WabAEL-bookmarks\t1\nbad record\n9\t1\tvalid\\tTitle\thttp://example.org/\t\n",
                       self.bookmarks)
        output = self.dump("wabael://bookmarks")
        self.assertIn("valid\tTitle", output.stdout)
        self.assertIn("1 matching records", output.stdout)
        self.bookmarks.unlink()
        target = self.configure("protected", self.root / "sentinel")
        self.bookmarks.symlink_to(target)
        with self.terminal("wabael://data", "--no-config") as ui:
            ui.wait_text("Browsing data")
            ui.open_number(self.menu("data", "Delete all bookmarks"))
            ui.key(b"y")
            ui.wait_text("Unable to update local data")
            ui.key(b"q")
        self.assertEqual(target.read_text(), "protected")
        self.assertTrue(self.bookmarks.is_symlink())
        self.assertFalse(any(self.root.rglob("*.tmp")))


if __name__ == "__main__":
    unittest.main(verbosity=2)
