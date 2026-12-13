#!/usr/bin/env python3
"""Exercise real ncurses sessions through a Linux pseudo-terminal."""

import codecs
import contextlib
import fcntl
import os
import pty
import re
import select
import signal
import struct
import subprocess
import termios
import time
import unicodedata
import unittest
from unittest.mock import patch

from test_cli import BINARY, ENVIRONMENT, start_server


class Screen:
    """Read the cursor, erase, and style sequences emitted by the xterm entry."""

    sequence = re.compile(r"\x1b\[([0-9;?]*)([@-~])|\x1b[()][A-Za-z0-9]|\x1b[=>DM]")

    def __init__(self, rows, columns):
        self.resize(rows, columns)
        self.decoder = codecs.getincrementaldecoder("utf-8")(errors="replace")
        self.pending = ""

    def resize(self, rows, columns):
        self.rows, self.columns = rows, columns
        self.cells = {}
        self.row = self.column = 0
        self.top, self.bottom = 0, rows - 1
        self.foreground = None
        self.underline = False
        self.reverse = False

    def feed(self, data):
        self.pending += self.decoder.decode(data)
        position = 0
        while position < len(self.pending):
            char = self.pending[position]
            if char == "\x1b":
                match = self.sequence.match(self.pending, position)
                if match is None:
                    if len(self.pending) - position < 32:
                        break
                    raise AssertionError(f"Unexpected terminal sequence: {self.pending[position:]!r}")
                if match.group(2) and not match.group(1).startswith("?"):
                    values = [int(field or "0") for field in match.group(1).split(";")]
                    self.control(match.group(2), values)
                elif match.group() == "\x1bM":
                    if self.row == self.top:
                        self.scroll(self.top, self.bottom, 1)
                    else:
                        self.row -= 1
                elif match.group() == "\x1bD":
                    self.line_feed()
                position = match.end()
                continue

            if char == "\r":
                self.column = 0
            elif char == "\n":
                self.line_feed()
            elif char == "\t":
                self.column += 8 - self.column % 8
            elif char == "\b":
                self.column = max(0, self.column - 1)
            elif char >= " ":
                if unicodedata.combining(char):
                    key = (self.row, max(0, self.column - 1))
                    old, color, underline, reverse = self.cells.get(key, (" ", None, False, False))
                    self.cells[key] = (old + char, color, underline, reverse)
                else:
                    self.cells[(self.row, self.column)] = (char, self.foreground, self.underline, self.reverse)
                    self.column += 2 if unicodedata.east_asian_width(char) in "WF" else 1
            position += 1
        self.pending = self.pending[position:]

    def line_feed(self):
        if self.row == self.bottom:
            self.scroll(self.top, self.bottom, -1)
        else:
            self.row += 1

    def scroll(self, top, bottom, shift):
        updated = {}
        for (row, column), cell in self.cells.items():
            if not top <= row <= bottom:
                updated[(row, column)] = cell
            elif top <= row + shift <= bottom:
                updated[(row + shift, column)] = cell
        self.cells = updated

    def control(self, command, values):
        amount = values[0] or 1
        if command in ("H", "f"):
            self.row = amount - 1
            self.column = (values[1] if len(values) > 1 and values[1] else 1) - 1
        elif command == "d":
            self.row = amount - 1
        elif command == "G":
            self.column = amount - 1
        elif command == "A":
            self.row -= amount
        elif command == "B":
            self.row += amount
        elif command == "C":
            self.column += amount
        elif command == "D":
            self.column -= amount
        elif command == "r":
            self.top = amount - 1
            self.bottom = (values[1] if len(values) > 1 and values[1] else self.rows) - 1
        elif command in ("L", "M"):
            self.scroll(self.row, self.bottom, amount if command == "L" else -amount)
        elif command == "J" and values[0] == 2:
            self.cells.clear()
        elif command in ("K", "X"):
            end = self.columns if command == "K" else self.column + amount
            for column in range(self.column, end):
                self.cells.pop((self.row, column), None)
        elif command == "m":
            for value in values:
                if value == 0:
                    self.foreground = None
                    self.underline = False
                    self.reverse = False
                elif value == 7:
                    self.reverse = True
                elif value == 27:
                    self.reverse = False
                elif value == 4:
                    self.underline = True
                elif value == 24:
                    self.underline = False
                elif 30 <= value <= 37:
                    self.foreground = value
                elif value == 39:
                    self.foreground = None

    def line(self, row):
        return "".join(self.cells.get((row, col), (" ", None, False))[0]
                       for col in range(self.columns)).rstrip()

    def text(self):
        return "\n".join(self.line(row) for row in range(self.rows))

    def word_cells(self, word):
        for row in range(self.rows):
            for column in range(self.columns):
                cells = [self.cells.get((row, col), (" ", None, False, False))
                         for col in range(column, min(self.columns, column + len(word)))]
                if "".join(cell[0] for cell in cells) == word:
                    return cells
        raise AssertionError(f"{word!r} missing from screen:\n{self.text()}")

    def styles(self, word):
        return {(cell[1], cell[2]) for cell in self.word_cells(word)}

    def selected(self, word):
        try:
            return all(cell[3] for cell in self.word_cells(word))
        except AssertionError:
            return False


class Session:
    def __init__(self, master, slave, process, rows, columns):
        self.master, self.slave, self.process = master, slave, process
        os.set_blocking(master, False)
        self.screen = Screen(rows, columns)

    def drain(self, timeout=0.02):
        if select.select([self.master], [], [], timeout)[0]:
            try:
                data = os.read(self.master, 65536)
            except BlockingIOError:
                return False
            self.screen.feed(data)
            return bool(data)
        return False

    def wait_screen(self, predicate):
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            self.drain(0.05)
            if predicate(self.screen):
                while self.drain():
                    pass
                if predicate(self.screen):
                    return
            if self.process.poll() is not None:
                # A short-lived dump can write and exit between select and poll.
                while self.drain(0):
                    pass
                if predicate(self.screen):
                    return
                break
        raise AssertionError(f"Unexpected screen:\n{self.screen.text()}")

    def key(self, key):
        remaining = memoryview(key)
        deadline = time.monotonic() + 5
        while remaining:
            timeout = max(0, deadline - time.monotonic())
            if not timeout:
                raise AssertionError(f"PTY input stalled with {len(remaining)} bytes left")
            readable, writable, _ = select.select([self.master], [self.master], [], timeout)
            if readable:
                self.drain(0)
            if writable:
                try:
                    remaining = remaining[os.write(self.master, remaining):]
                except BlockingIOError:
                    continue

    def resize(self, rows, columns):
        self.screen.resize(rows, columns)
        set_size(self.slave, rows, columns)
        self.process.send_signal(signal.SIGWINCH)

    def range(self):
        line = self.screen.line(self.screen.rows - 2)
        match = re.search(r"Lines (\d+)-(\d+)/(\d+)", line)
        return tuple(map(int, match.groups())) if match else None

    def wait_text(self, text):
        self.wait_screen(lambda screen: text in screen.text())

    def paste(self, text):
        self.key(b"\x1b[200~" + text.encode() + b"\x1b[201~")

    def open_address(self, text):
        self.key(b"\x0c\x15")
        self.paste(text)
        self.key(b"\r")

    def open_number(self, number):
        self.key(f"{number}\r".encode())

    def wait_top(self, top):
        self.wait_screen(lambda _: self.range() is not None and self.range()[0] == top)


def set_size(slave, rows, columns):
    fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", rows, columns, 0, 0))


class TuiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = start_server(cls)
        cls.url = f"http://127.0.0.1:{cls.server.server_port}"

    @contextlib.contextmanager
    def terminal(self, path, rows=11, columns=36, *, term="xterm", flags=()):
        master, slave = pty.openpty()
        try:
            set_size(slave, rows, columns)
            original = termios.tcgetattr(slave)
            with subprocess.Popen(
                [BINARY, *flags, *([self.url + path] if path else [])], stdin=slave, stdout=slave, stderr=subprocess.PIPE,
                env={**ENVIRONMENT, "TERM": term, "LC_ALL": "C.UTF-8"},
            ) as process:
                session = Session(master, slave, process, rows, columns)
                try:
                    yield session
                    errors = process.communicate(timeout=5)[1]
                    self.assertEqual(process.returncode, 0, errors)
                    self.assertEqual(errors, b"")
                    self.assertEqual(termios.tcgetattr(slave), original)
                finally:
                    if process.poll() is None:
                        process.kill()
        finally:
            os.close(master)
            os.close(slave)

    def test_scroll_keys_link_colors_and_real_http_status(self):
        with self.terminal("/interactive", rows=13) as ui:
            ui.wait_top(1)
            start, end, total = ui.range()
            self.assertEqual(start, 1)
            self.assertEqual(end, 9)
            self.assertGreater(total, end)
            self.assertIn("HTTP 201 | HTTP", ui.screen.text())
            self.assertIn("URL: " + self.url, ui.screen.text())
            self.assertEqual(ui.screen.styles("[1]"), {(37, False)})
            self.assertEqual(ui.screen.styles("linked words"), {(36, False)})
            self.assertEqual(ui.screen.styles("multiple lines"), {(36, False)})
            self.assertEqual(ui.screen.styles("0.7.0-dev"), {(37, False)})
            self.assertIn("cafe\u0301", ui.screen.text())

            ui.key(b"\x1bOA")  # Up at the top
            ui.key(b"\x1bOB")
            ui.wait_top(2)
            ui.key(b"k")
            ui.wait_top(1)
            ui.key(b" ")
            ui.wait_top(10)
            ui.key(b"b")
            ui.wait_top(1)
            ui.key(b"\x1b[6~")
            ui.wait_top(10)
            ui.key(b"\x1b[5~")
            ui.wait_top(1)
            ui.key(b"\x1bOF")
            ui.wait_top(total - 8)
            self.assertEqual(ui.range()[1], total)
            self.assertIn("Links:", ui.screen.text())
            ui.key(b"j")  # Down at the bottom
            ui.key(b"\x1bOH")
            ui.wait_top(1)
            ui.key(b"G")
            ui.wait_top(total - 8)
            ui.key(b"g")
            ui.wait_top(1)
            ui.key(b"Q")

    def test_resize_reflows_preserves_anchor_and_never_refetches(self):
        count = self.server.requests["/interactive"]
        with self.terminal("/interactive", columns=58) as ui:
            ui.wait_top(1)
            original_total = ui.range()[2]
            ui.key(b" ")
            ui.wait_top(8)
            anchor = ui.screen.line(2)
            self.assertTrue(anchor)
            ui.resize(11, 27)
            ui.wait_screen(lambda _: ui.range() is not None and ui.range()[2] > original_total)
            self.assertTrue(anchor.startswith(ui.screen.line(2)), ui.screen.text())
            ui.resize(3, 20)
            ui.wait_screen(lambda screen: "Terminal too small." in screen.text())
            self.assertIn("Press Q to quit.", ui.screen.text())
            ui.resize(11, 58)
            ui.wait_top(8)
            self.assertEqual(ui.screen.line(2), anchor)
            ui.key(b"\x03")  # Raw Ctrl+C restores the original terminal mode.
        self.assertEqual(self.server.requests["/interactive"], count + 1)

    def test_empty_tiny_terminal_and_external_signal(self):
        with self.terminal("/empty", rows=3, columns=20) as ui:
            ui.wait_screen(lambda screen: "Press Q to quit." in screen.text())
            ui.resize(9, 48)
            ui.wait_top(0)
            self.assertEqual(ui.range(), (0, 0, 0))
            ui.process.send_signal(signal.SIGTERM)

    def test_monochrome_link_and_safe_terminal_output(self):
        with self.terminal("/interactive", rows=13, term="vt100") as ui:
            ui.wait_top(1)
            self.assertEqual(ui.screen.styles("[1]"), {(None, False)})
            self.assertEqual(ui.screen.styles("linked words"), {(None, True)})
            ui.key(b"q")
        with self.terminal("/html-controls", columns=48) as ui:
            ui.wait_screen(lambda screen: "startred-end! café" in screen.text())
            self.assertNotIn("title", ui.screen.text())
            ui.key(b"q")

    def test_dump_override_with_tty(self):
        with self.terminal("/plain", flags=("--dump",)) as ui:
            ui.wait_screen(lambda screen: "Hello," in screen.text())
            self.assertNotIn("WabAEL", ui.screen.text())


    def test_links_wrap_cycle_resize_and_open(self):
        with self.terminal("/nav/start", rows=11, columns=42) as ui:
            ui.wait_text("Page A")
            ui.wait_text("/nav/site/a")
            ui.key(b"\t")
            ui.wait_screen(lambda scr: scr.selected("long linked label") and
                           scr.selected("across lines"))
            self.assertFalse(ui.screen.selected("Ordinary [1]"))
            ui.wait_text("Link: " + self.url + "/nav/target/b")
            ui.resize(11, 80)
            ui.wait_text("Link: " + self.url + "/nav/target/b")
            self.assertTrue(ui.screen.selected("long linked label"))
            ui.key(b"\x1b[Z")
            ui.wait_text("/file-redirect")
            self.assertTrue(ui.screen.selected("Blocked redirect"))
            ui.key(b"\t")
            ui.wait_text("Link: " + self.url + "/nav/target/b")
            ui.key(b"\x1b")
            ui.wait_screen(lambda scr: "Link: " not in scr.text())
            ui.key(b"\t")
            ui.wait_text("Link: " + self.url + "/nav/target/b")
            ui.key(b"\r")
            ui.wait_text("Page B")
            ui.key(b"q")

    def test_narrow_url_preview_pages(self):
        with self.terminal("/nav/start", columns=32) as ui:
            ui.wait_text("Page A")
            ui.key(b"\t")
            ui.wait_screen(lambda scr: scr.line(8).startswith("Link: http") and
                           scr.line(8).endswith(">"))
            first = ui.screen.line(8)[6:-1].rstrip()
            ui.key(b"\x1bOC")
            ui.wait_screen(lambda scr: scr.line(8).endswith("<"))
            second = ui.screen.line(8)[6:-1].rstrip()
            self.assertEqual(first + second, self.url + "/nav/target/b")
            ui.key(b"\x1bOD")
            ui.wait_screen(lambda scr: scr.line(8).startswith("Link: http"))
            ui.key(b"q")

    def test_number_edit_missing_and_no_links(self):
        with self.terminal("/nav/start", columns=66) as ui:
            ui.wait_text("Page A")
            ui.key(b"123")
            ui.wait_text("Open link: 123_")
            ui.key(b"\x7f")
            ui.wait_text("Open link: 12_")
            ui.key(b"\x1b")
            ui.wait_screen(lambda scr: "Open link:" not in scr.text())
            ui.open_number(9999999999)
            ui.wait_text("Link number not found")
            self.assertIn("Page A", ui.screen.text())
            ui.open_number(7)
            ui.wait_text("Page D")
            ui.key(b"\t\x1b[Z\r")
            ui.wait_screen(lambda scr: "Page D" in scr.text() and "Link: " not in scr.text())
            ui.key(b"q")

    def test_id_named_and_missing_anchors_without_requests(self):
        before = self.server.requests["/nav/site/a"]
        with self.terminal("/nav/start", rows=9, columns=66) as ui:
            ui.wait_text("Page A")
            ui.open_number(2)
            ui.wait_text("Legacy anchor target")
            ui.wait_text("/nav/site/a#legacy")
            self.assertGreater(ui.range()[0], 1)
            ui.key(b"[")
            ui.wait_top(1)
            ui.open_number(3)
            ui.wait_text("Chinese anchor target")
            self.assertGreater(ui.range()[0], 1)
            ui.open_number(4)
            ui.wait_text("Anchor not found")
            self.assertIn("Chinese anchor target", ui.screen.text())
            ui.open_number(10)
            ui.wait_top(1)
            ui.wait_text("Page A")
            ui.key(b"q")
        self.assertEqual(self.server.requests["/nav/site/a"], before + 1)

    def test_history_branch_reload_and_restored_reading_position(self):
        before_c = self.server.requests["/nav/target/c"]
        before_b = self.server.requests["/nav/target/b"]
        with self.terminal("/nav/start", rows=12, columns=70) as ui:
            ui.wait_text("Page A")
            ui.open_number(1)
            ui.wait_text("Page B")
            ui.key(b"\t")
            ui.wait_text("/nav/target/c")
            ui.key(b"jjj")
            ui.wait_top(4)
            anchor = ui.screen.line(2)
            ui.key(b"\r")
            ui.wait_text(f"C visit {before_c + 1}")
            ui.key(b"\x1b[1;3D")
            ui.wait_top(4)
            self.assertEqual(ui.screen.line(2), anchor)
            ui.wait_text("Link: " + self.url + "/nav/target/c")
            ui.key(b"\x1b[1;3C")
            ui.wait_text(f"C visit {before_c + 1}")
            ui.key(b"r")
            ui.wait_text(f"C visit {before_c + 2}")
            ui.key(b"[")
            ui.wait_top(4)
            self.assertEqual(ui.screen.line(2), anchor)
            ui.open_number(2)
            ui.wait_text("Page D")
            ui.key(b"]")
            ui.wait_text("No forward page")
            ui.key(b"[")
            ui.wait_top(4)
            ui.key(b"]")
            ui.wait_text("Page D")
            ui.key(b"q")
        self.assertEqual(self.server.requests["/nav/target/b"], before_b + 1)
        self.assertEqual(self.server.requests["/nav/target/c"], before_c + 2)

    def test_navigation_failures_and_cancellation_keep_page(self):
        self.server.slow_started.clear()
        self.server.cancel_seen.clear()
        with self.terminal("/nav/start", rows=10, columns=70) as ui:
            ui.wait_text("Page A")
            ui.key(b"j")
            ui.wait_top(2)
            for number, error in (
                (5, "HTTP status 404"), (11, "HTTP status 500"),
                (12, "unsupported response type"), (13, "8 MiB limit"),
                (14, "protocol"),
            ):
                with self.subTest(number=number):
                    ui.open_number(number)
                    ui.wait_text(error)
                    self.assertEqual(ui.range()[0], 2)
                    self.assertIn("HTTP 200 | HTTP", ui.screen.text())
            ui.open_number(6)
            ui.wait_text("Esc Cancel")
            self.assertTrue(self.server.slow_started.wait(2))
            ui.key(b"\x1b")
            ui.wait_text("Request cancelled")
            self.assertTrue(self.server.cancel_seen.wait(2))
            self.assertEqual(ui.range()[0], 2)
            ui.key(b"[")
            ui.wait_text("No back page")
            ui.open_number(7)
            ui.wait_text("Page D")
            ui.key(b"q")

    def test_cache_eviction_refetches_history_url(self):
        before = self.server.requests.copy()
        with self.terminal("/nav/chain/0", columns=66) as ui:
            ui.wait_text("Chain page 00")
            for number in range(1, 11):
                ui.open_number(1)
                ui.wait_text(f"Chain page {number:02}")
            for number in range(9, 1, -1):
                ui.key(b"[")
                ui.wait_text(f"Chain page {number:02}")
                path = f"/nav/chain/{number}"
                self.assertEqual(self.server.requests[path], before[path] + 1)
            ui.key(b"[")
            ui.wait_text("Chain page 01")
            self.assertEqual(self.server.requests["/nav/chain/1"], before["/nav/chain/1"] + 2)
            ui.key(b"q")

    def test_history_limit_and_ctrl_c_during_initial_request(self):
        with self.terminal("/nav/chain/0", columns=66) as ui:
            ui.wait_text("Chain page 00")
            for number in range(1, 34):
                ui.open_number(1)
                ui.wait_text(f"Chain page {number:02}")
            for number in range(32, 1, -1):
                ui.key(b"[")
                ui.wait_text(f"Chain page {number:02}")
            ui.key(b"[")
            ui.wait_text("No back page")
            self.assertIn("Chain page 02", ui.screen.text())
            ui.key(b"q")

        self.server.slow_started.clear()
        self.server.cancel_seen.clear()
        with self.terminal("/nav/slow", columns=70) as ui:
            ui.wait_text("Esc Cancel")
            self.assertTrue(self.server.slow_started.wait(2))
            ui.key(b"\x03")
        self.assertTrue(self.server.cancel_seen.wait(2))

    def test_url_forms(self):
        with self.terminal("/nav/base", columns=72) as ui:
            ui.wait_text("Base page")
            ui.open_number(1)
            ui.wait_text("Page B")
            ui.key(b"q")
        with self.terminal("/nav/forms", columns=72) as ui:
            ui.wait_text("URL forms")
            ui.open_number(1)
            ui.wait_text("/nav/site/d?via=protocol")
            ui.key(b"[")
            ui.wait_text("URL forms")
            ui.open_number(2)
            ui.wait_text("/nav/site/d?via=absolute")
            ui.key(b"q")
        with self.terminal("/nav/start", columns=72) as ui:
            ui.wait_text("Page A")
            ui.open_number(9)
            ui.wait_text("Query destination")
            ui.key(b"q")


    def test_home_address_editing_and_privacy(self):
        template = self.url + "/browse/search?q={query}"
        requests = self.server.requests.copy()
        with self.terminal(None, columns=73, flags=("--search-url", template)) as ui:
            ui.wait_text("wabael://home")
            ui.wait_text("The Web, in its purest form.")
            self.assertEqual(self.server.requests, requests)

            ui.key(b"\r")
            ui.wait_text("Enter Confirm")
            ui.paste("日本 語Q")
            ui.wait_text("Q")
            ui.key(b"\x1bOD\x1b[3~")
            ui.wait_screen(lambda scr: "Q" not in scr.line(1))
            ui.key(b"\x17")
            ui.wait_text("URL: 日 本")
            ui.key(b"\x1bOH\x1bOF\x01\x05\x1b")
            ui.wait_text("wabael://home")
            self.assertEqual(self.server.requests, requests)

            ui.open_address("wabael://home")
            ui.wait_screen(lambda scr: scr.line(1).endswith("wabael://home") and
                           "Enter Confirm" not in scr.text())
            self.assertEqual(self.server.requests, requests)
            ui.open_address("file:///etc/hosts")
            ui.wait_text("Unsupported URL scheme")
            ui.open_address("")
            ui.wait_text("Enter an address or search query")
            ui.open_address(self.url + "/browse/reading")
            ui.wait_text("Reading fixture")
            ui.open_address(self.url + "/browse/missing")
            ui.wait_text("HTTP status 404")
            self.assertIn("Reading fixture", ui.screen.text())
            self.assertFalse(any(path.startswith("/browse/search") and
                                 self.server.requests[path] > requests[path]
                                 for path in self.server.requests))
            ui.key(b"\x1b[1;3H")
            ui.wait_text("wabael://home")
            ui.key(b"[")
            ui.wait_text("Reading fixture")
            ui.key(b"H")
            ui.wait_text("wabael://home")
            ui.key(b"q")

    def test_search_results_history_and_unavailable_provider(self):
        template = self.url + "/browse/search?q={query}"
        with self.terminal(None, columns=77, flags=("--search-url", template)) as ui:
            ui.wait_text("Custom search")
            ui.open_address("如何开发操作系统")
            ui.wait_text("Reading result [1]")
            query_path = "/browse/search?q=%E5%A6%82%E4%BD%95%E5%BC%80%E5%8F%91%E6%93%8D%E4%BD%9C%E7%B3%BB%E7%BB%9F"
            self.assertGreater(self.server.requests[query_path], 0)
            ui.key(b"\t\r")
            ui.wait_text("Reading fixture")
            ui.key(b"[")
            ui.wait_text("Reading result [1]")
            ui.open_address("? example.com +&")
            ui.wait_text("Reading result [1]")
            path = "/browse/search?q=example.com%20%2B%26"
            ui.wait_screen(lambda _: self.server.requests[path] > 0)
            ui.open_address("unavailable")
            ui.wait_text("HTTP status 429")
            self.assertIn("Reading result [1]", ui.screen.text())
            ui.key(b"q")

    def test_tab_keys_new_links_and_independent_history(self):
        with self.terminal("/nav/start", rows=13, columns=70) as ui:
            ui.wait_text("Page A")
            ui.key(b"\t")
            ui.wait_text("Link: " + self.url + "/nav/target/b")
            ui.key(b"\x1b[13;2u")
            ui.wait_screen(lambda scr: scr.line(1).endswith("/nav/target/b"))
            ui.wait_text("[2")
            ui.open_number(1)
            ui.wait_text("Page C")
            ui.key(b"\x1b[9;6u")
            ui.wait_screen(lambda scr: scr.line(1).endswith("/nav/site/a"))
            ui.wait_text("Link: " + self.url + "/nav/target/b")
            ui.key(b"[")
            ui.wait_text("No back page")
            ui.key(b"\x1b[9;5u")
            ui.wait_screen(lambda scr: scr.line(1).endswith("/nav/target/c"))
            ui.key(b"[")
            ui.wait_screen(lambda scr: scr.line(1).endswith("/nav/target/b"))
            ui.key(b"\x1b1")
            ui.wait_screen(lambda scr: scr.line(1).endswith("/nav/site/a"))
            ui.key(b"T")
            ui.wait_text("[3")
            ui.wait_screen(lambda scr: scr.line(1).endswith("/nav/target/b"))
            ui.key(b"x\x17")
            ui.wait_screen(lambda scr: scr.line(1).endswith("/nav/site/a"))
            ui.key(b"x")
            ui.wait_text("wabael://home")
            ui.key(b"q")

    def test_find_matches_wrap_resize_and_remain_with_tab(self):
        with self.terminal("/browse/reading", rows=18, columns=35) as ui:
            ui.wait_text("Reading fixture")
            ui.key(b"/")
            ui.paste("operating system development")
            ui.key(b"\r")
            ui.wait_text("Find: 1 / 2")
            self.assertTrue(ui.screen.selected("OPERATING"))
            self.assertTrue(ui.screen.selected("DEVELOPMENT"))
            ui.key(b"N")
            ui.wait_text("Find: 2 / 2")
            ui.key(b"n")
            ui.wait_text("Find: 1 / 2")
            ui.resize(16, 63)
            ui.wait_text("Find: 1 / 2")
            ui.key(b"\x06\x15")
            ui.paste("中文")
            ui.key(b"\r")
            ui.wait_text("Find: 1 / 2")
            ui.key(b"n")
            ui.wait_text("Find: 2 / 2")
            ui.key(b"\x14")
            ui.wait_text("wabael://home")
            self.assertNotIn("Find: 2 / 2", ui.screen.text())
            ui.key(b"{")
            ui.wait_text("Find: 2 / 2")
            ui.key(b"/\x15")
            ui.paste("hidden test string")
            ui.key(b"\r")
            ui.wait_text("Find: No matches")
            ui.key(b"\x1b")
            ui.wait_screen(lambda scr: "Find:" not in scr.text())
            ui.key(b"}")
            ui.wait_text("wabael://home")
            ui.key(b"q")

    def test_background_request_ownership_and_close_cancels(self):
        self.server.background_started.clear()
        self.server.background_release.clear()
        self.server.slow_started.clear()
        self.server.cancel_seen.clear()
        with self.terminal(None, columns=77) as ui:
            ui.wait_text("wabael://home")
            ui.key(b"t")
            ui.wait_text("[2 Home]")
            ui.open_address(self.url + "/browse/background")
            ui.wait_text("Esc Cancel")
            self.assertTrue(self.server.background_started.wait(2))
            ui.key(b"\x1b1x")
            ui.wait_text("Esc Cancel")
            ui.key(b"t")
            ui.wait_text("wabael://home")
            count = self.server.requests["/browse/missing"]
            ui.open_address(self.url + "/browse/missing")
            ui.wait_text("Another tab is loading")
            self.assertEqual(self.server.requests["/browse/missing"], count)
            self.server.background_release.set()
            ui.wait_text("Async Result")
            self.assertTrue(ui.screen.line(1).endswith("wabael://home"))
            ui.key(b"{")
            ui.wait_text("Background document")

            ui.open_address(self.url + "/nav/slow")
            ui.wait_text("Esc Cancel")
            self.assertTrue(self.server.slow_started.wait(2))
            ui.key(b"\x17")
            ui.wait_text("wabael://home")
            self.assertTrue(self.server.cancel_seen.wait(2))
            ui.key(b"q")

    def test_shared_cache_evicts_inactive_tab_and_preserves_position(self):
        first = "/browse/large/A"
        initial = self.server.requests[first]
        with self.terminal(first, rows=10, columns=65) as ui:
            ui.wait_text(f"Large A visit {initial + 1}")
            ui.key(b"j")
            ui.wait_top(2)
            ui.key(b"t")
            ui.wait_text("wabael://home")
            ui.open_address(self.url + "/browse/large/B")
            ui.wait_text("Large B visit")
            ui.key(b"t")
            ui.wait_text("wabael://home")
            ui.key(b"\x1b1")
            ui.wait_screen(lambda scr: scr.line(1).endswith(first))
            ui.wait_top(2)
            self.assertEqual(self.server.requests[first], initial + 2)
            self.assertIn("Saved row", ui.screen.text())
            ui.key(b"q")

    def test_tab_limit_and_oversized_paste(self):
        with self.terminal(None, columns=77) as ui:
            ui.wait_text("wabael://home")
            ui.key(b"t" * 17)
            ui.wait_text("Tab limit reached")
            self.assertIn("[16 Home]", ui.screen.text())
            ui.key(b"\x0c")
            ui.wait_text("Enter Confirm")
            write = os.write
            split = False

            def short_write(fd, data):
                nonlocal split
                if not split and fd == ui.master and len(data) > 16000:
                    # Send the opener and the first byte of 中 separately.
                    count = write(fd, data[:7])
                    split = True
                    time.sleep(0.10)
                    return count
                return write(fd, data)

            with patch("os.write", side_effect=short_write):
                ui.paste("中" * 5800 + "hidden tail")
            self.assertTrue(split)
            ui.wait_screen(lambda scr: "中" in scr.line(1))
            self.assertRegex(ui.screen.line(1), r"^URL: (?:中 *)+$")
            self.assertNotIn("hidden tail", ui.screen.line(1))
            self.assertNotIn("�", ui.screen.line(1))
            ui.key(b"\x1bq")


if __name__ == "__main__":
    unittest.main(verbosity=2)
