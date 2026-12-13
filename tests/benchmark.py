"""Loopback end-to-end measurements. Invoke with the release binary path."""
import json
import math
import os
from pathlib import Path
import statistics
import subprocess
import sys
import time

from test_web import WebTests, Handler
from test_cli import BINARY

page = "<title>Benchmark fixture</title>" + "<p>Unicode 中文 paragraph</p>" * 5000
payload = b"x" * (8 * 1024 * 1024)
original = Handler.do_GET


def serve(self):
    if self.path == "/throughput.bin":
        self.reply(payload, "application/octet-stream")
    elif self.path == "/first":
        self.server.events.append("first")
        self.reply("<title>First fixture</title><p>matchword</p>")
    elif self.path == "/large":
        self.reply(page)
    else:
        original(self)


def wait(ui, text):
    deadline = time.monotonic() + 5
    while text not in ui.screen.text():
        if time.monotonic() >= deadline:
            raise AssertionError(ui.screen.text())
        ui.drain(.005)


def ticks(pid):
    return sum(map(int, Path(f"/proc/{pid}/stat").read_text().split()[13:15]))


def measure(case):
    results = {}
    start = time.perf_counter()
    with case.terminal() as ui:
        wait(ui, "Ctrl+L")
        results["start_ms"] = (time.perf_counter() - start) * 1000
        pid = ui.process.pid
        results["home_KiB"] = case.rss(pid)
        before = ticks(pid)
        time.sleep(.5)
        results["idle_ticks"] = ticks(pid) - before
        ui.open_address(case.url + "/ordinary")
        wait(ui, "Ordinary page")
        results["page_KiB"] = case.rss(pid)
        previous = 1
        for count in (5, 10, 16):
            ui.key(b"t" * (count - previous))
            wait(ui, f"[{count} Home]")
            results[f"tabs{count}_KiB"] = case.rss(pid)
            previous = count
        ui.key(b"q")
    start = time.perf_counter()
    subprocess.run([BINARY, "--dump", case.url + "/large"], env=case.env,
                   stdout=subprocess.DEVNULL, check=True, timeout=10)
    results["large_dump_ms"] = (time.perf_counter() - start) * 1000
    return results


def interactions(case):
    results = {}
    case.http.events.clear()
    with case.terminal(case.url + "/first") as ui:
        wait(ui, "matchword")
        ui.open_address(case.url + "/ordinary")
        wait(ui, "Ordinary page")
        for key, text, label in [(b"[", "matchword", "cached_back_ms"),
                                 (b"/matchword\r", "Find: 1 / 1", "find_ms"),
                                 (b"t", "URL: wabael://home", None),
                                 (b"{", "Find: 1 / 1", "switch_ms")]:
            start = time.perf_counter()
            ui.key(key)
            wait(ui, text)
            if label:
                results[label] = (time.perf_counter() - start) * 1000
        case.assertEqual(case.http.events.count("first"), 1)
        ui.open_address(case.url + "/throughput.bin")
        wait(ui, "W to download")
        ui.key(b"W\r")
        wait(ui, "Download to:")
        start = time.perf_counter()
        ui.key(b"y")
        wait(ui, "Completed")
        results["download_MiB_s"] = 8 / (time.perf_counter() - start)
        path = case.downloads / "throughput.bin"
        case.assertEqual(path.stat().st_size, len(payload))
        path.unlink()
        ui.key(b"q")
    return results


def stages(case, executable, samples):
    case.configure("[privacy]\nsave_history = true\n")
    for name, folder in [("bookmarks", "data"), ("history", "state")]:
        records = "".join(f"{i}\t1\tSample\thttps://example.org/{i}\t\n" for i in range(1, 101))
        case.configure(f"WabAEL-{name}\t1\n" + records, case.root / folder / f"wabael/{name}.tsv")
    result = subprocess.run([executable], env=case.env, input=page.encode(), stdout=subprocess.PIPE,
                            check=True, timeout=15)
    keys = ["parse_ms", "render_ms", "layout_ms", "profile_ms", "records_ms"]
    for sample, row in zip(samples, result.stdout.splitlines(), strict=True):
        sample.update(zip(keys, map(float, row.split()), strict=True))


if __name__ == "__main__":
    Handler.do_GET = serve
    WebTests.setUpClass()
    case = WebTests()
    try:
        case.setUp()
        measure(case)
        samples = [measure(case) for _ in range(15)]
        interactions(case)
        for sample in samples:
            sample.update(interactions(case))
        if len(sys.argv) > 1:
            stages(case, sys.argv[1], samples)
        print("binary", BINARY.stat().st_size, "fixture", len(page.encode()), "tick rate", os.sysconf("SC_CLK_TCK"))
        for key in samples[0]:
            values = sorted(sample[key] for sample in samples)
            print(key, round(statistics.median(values), 3), round(values[math.ceil(.9 * len(values))-1], 3))
        print(json.dumps(samples))
    finally:
        case.doCleanups()
        WebTests.doClassCleanups()
