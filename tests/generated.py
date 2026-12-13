"""Seeded functional fuzzing of valid browser workflows over loopback."""
from pathlib import Path
import random
import sys
import time
from urllib.parse import urlencode

from test_web import Handler, WebTests

original = Handler.do_GET


def generated(self):
    if self.path.startswith("/sample/"):
        title, markup, name, disposition = self.server.fixture
        self.reply(f"<title>{title}</title>{markup}", Content_Disposition="inline")
    elif self.path.startswith("/result/"):
        self.server.events.append(self.path)
        self.reply(f"<title>Saved {self.server.fixture[0]}</title>")
    elif self.path == "/file":
        self.reply(b"sample", "application/octet-stream", Content_Disposition=self.server.fixture[3])
    else:
        original(self)


def expect(ui, text):
    deadline = time.monotonic() + 5
    while text not in ui.screen.text():
        if time.monotonic() > deadline or ui.process.poll() is not None:
            raise AssertionError(ui.screen.text())
        ui.drain(.005)


def run(case, duration):
    seed = 707
    rng = random.Random(seed)
    with case.terminal(None, "--private") as ui:
        expect(ui, "Ctrl+L")
        start = time.monotonic()
        count = 0
        while time.monotonic() - start < duration:
            title = f"Sample-{count:09d}"
            tag = rng.choice(["p", "div", "section", "article"])
            value = "".join(rng.choices("abc 中文é012+-@", k=rng.randint(1, 30)))
            name = f"report-{rng.randrange(1000000)}.txt"
            disposition = rng.choice([f'attachment; filename="{name}"',
                                      f"attachment; filename*=UTF-8''{name}"])
            route = f"/result/{rng.randrange(100000)}"
            markup = (f"<{tag}>Line {count}</{tag}><form action='{route}'>"
                      "<input name='q'><button>Save</button></form>")
            case.http.fixture = title, markup, name, disposition
            ui.open_address(case.url + f"/sample/{count}")
            expect(ui, title)
            ui.open_number(1)
            expect(ui, "q:")
            ui.paste(value)
            ui.key(b"\r")
            ui.open_number(2)
            expect(ui, "Y Confirm")
            ui.key(b"y")
            expect(ui, "Saved " + title)
            case.assertEqual(case.http.events[-1], route + "?" + urlencode({"q": value}))
            ui.open_address(case.url + "/file")
            expect(ui, "W to download")
            ui.key(b"W")
            expect(ui, name)
            ui.key(b"\x1b")
            expect(ui, "W to download")
            case.http.events.clear()
            count += 1
        ui.key(b"q")
        print(f"seed={seed} workflows={count} elapsed={time.monotonic()-start:.3f}s")
    case.assertEqual(list(Path(case.root).iterdir()), [])


if __name__ == "__main__":
    seconds = int(sys.argv[1])
    if seconds < 1:
        raise SystemExit("Duration must be positive")
    Handler.do_GET = generated
    WebTests.setUpClass()
    case = WebTests()
    try:
        case.setUp()
        run(case, seconds)
    finally:
        case.doCleanups()
        WebTests.doClassCleanups()
