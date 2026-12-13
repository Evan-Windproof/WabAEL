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
                    old, color, underline = self.cells.get(key, (" ", None, False))
                    self.cells[key] = (old + char, color, underline)
                else:
                    self.cells[(self.row, self.column)] = (char, self.foreground, self.underline)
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

    def styles(self, word):
        for row in range(self.rows):
            for column in range(self.columns):
                cells = [self.cells.get((row, col), (" ", None, False))
                         for col in range(column, min(self.columns, column + len(word)))]
                if "".join(cell[0] for cell in cells) == word:
                    return {(color, underline) for _, color, underline in cells}
        raise AssertionError(f"{word!r} missing from screen:\n{self.text()}")


class Session:
    def __init__(self, master, slave, process, rows, columns):
        self.master, self.slave, self.process = master, slave, process
        self.screen = Screen(rows, columns)

    def drain(self, timeout=0.02):
        if select.select([self.master], [], [], timeout)[0]:
            self.screen.feed(os.read(self.master, 65536))
            return True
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
                break
        raise AssertionError(f"Unexpected screen:\n{self.screen.text()}")

    def key(self, key):
        os.write(self.master, key)

    def resize(self, rows, columns):
        self.screen.resize(rows, columns)
        set_size(self.slave, rows, columns)
        self.process.send_signal(signal.SIGWINCH)

    def range(self):
        line = self.screen.line(self.screen.rows - 2)
        match = re.search(r"Lines (\d+)-(\d+)/(\d+)", line)
        return tuple(map(int, match.groups())) if match else None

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
                [BINARY, *flags, self.url + path], stdin=slave, stdout=slave, stderr=subprocess.PIPE,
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
            self.assertEqual(ui.screen.styles("0.2.0-dev"), {(37, False)})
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


if __name__ == "__main__":
    unittest.main(verbosity=2)
