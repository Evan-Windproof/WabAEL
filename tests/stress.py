"""Long-lived PTY exercising completed transitions, with loopback requests only."""
import os
from threading import Event

from generated import expect
from test_web import Handler, WebTests

original = Handler.do_GET
started = Event()


def serve(self):
    if self.path == "/pending":
        started.set()
        # Wait until the browser closes this request.
        self.connection.settimeout(5)
        try:
            self.connection.recv(1)
        except (OSError, TimeoutError):
            pass
    else:
        original(self)


def sample(case, ui):
    pid = ui.process.pid
    return case.rss(pid), len(os.listdir(f"/proc/{pid}/fd"))


def exercise(case):
    with case.terminal(None, "--private") as ui:
        expect(ui, "Ctrl+L")
        for block in range(10):
            for _ in range(100):
                ui.key(b"t")
                expect(ui, "[2 Home]")
                ui.key(b"x")
                expect(ui, "Browsing history [3]")
                ui.key(b"A")
                expect(ui, "About WabAEL\n")
                ui.key(b"[")
                expect(ui, "URL: wabael://home")
            for _ in range(25):
                for rows in (14, 19):
                    ui.resize(rows, 100)
                    expect(ui, "Ctrl+L")
                    ui.key(b"\t")
                    expect(ui, "Local action")
                    ui.key(b"\x1b")
                    expect(ui, "Ctrl+L")
            for _ in range(20):
                started.clear()
                ui.open_address(case.url + "/pending")
                if not started.wait(5):
                    raise AssertionError("Request did not start")
                ui.key(b"\x1b")
                expect(ui, "Request cancelled")
            for _ in range(10):
                ui.open_address(case.url + "/slow.bin")
                expect(ui, "W to download")
                ui.key(b"W\r")
                expect(ui, "File remains on disk")
                ui.key(b"y")
                expect(ui, "Downloading")
                ui.key(b"\x1b")
                expect(ui, "Download cancelled")
                case.assertEqual(list(case.downloads.iterdir()), [])
                ui.key(b"I")
                expect(ui, "URL: wabael://home")
            rss, descriptors = sample(case, ui)
            print(f"block={block+1} RSS_KiB={rss} fds={descriptors}", flush=True)
            if not block:
                initial = rss, descriptors
            case.assertLessEqual(descriptors, initial[1] + 1)
            case.assertLess(rss, initial[0] + 16384)
        ui.key(b"q")
    case.assertEqual(list(case.root.iterdir()), [case.downloads])
    print("1000 tab cycles, 1000 About/Back cycles, 500 resizes, 200 request cancels, 100 download cancels")


if __name__ == "__main__":
    Handler.do_GET = serve
    WebTests.setUpClass()
    case = WebTests()
    try:
        case.setUp()
        exercise(case)
    finally:
        case.doCleanups()
        WebTests.doClassCleanups()
