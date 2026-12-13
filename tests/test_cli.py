#!/usr/bin/env python3
"""Run end-to-end checks with a loopback server and no external requests."""

from collections import Counter
from gzip import compress
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import socket
import ssl
import subprocess
import sys
import tempfile
from threading import Event, Thread
import unittest
from urllib.parse import parse_qs, urlsplit

BINARY = Path(sys.argv.pop(1)).resolve()
FIXTURES = Path(__file__).with_name("fixtures")
MAX_BODY = 8 * 1024 * 1024
LIMIT_BODY = b"x" * MAX_BODY
LARGE_ZIPPED = compress(LIMIT_BODY + b"x")
CONTROL_TEXT = (
    "start\x1b[31mred\x1b[0m-\x1b]0;title\x07end"
    "\x1b]8;;https://example.test\x1b\\!\x1b]52;c;YQ==\x07\u009b2J café\r\n"
).encode()
ISOLATED_PROFILE = tempfile.TemporaryDirectory(prefix="wabael-tests-")
ENVIRONMENT = {
    **os.environ, "NO_PROXY": "*", "no_proxy": "*",
    "HOME": ISOLATED_PROFILE.name,
    "XDG_CONFIG_HOME": ISOLATED_PROFILE.name + "/config",
    "XDG_DATA_HOME": ISOLATED_PROFILE.name + "/data",
    "XDG_STATE_HOME": ISOLATED_PROFILE.name + "/state",
}


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_args):
        pass

    def do_GET(self):
        self.server.requests[self.path] += 1
        self.server.headers_seen[self.path] = self.headers
        if self.path in {"/redirect", "/limit-redirect"} or self.path.startswith("/chain/"):
            if self.path == "/redirect":
                target = "/pages/deep/index.html"
            elif self.path == "/limit-redirect":
                target = "/chain/0"
            else:
                number = int(self.path.rsplit("/", 1)[1])
                target = f"/chain/{number + 1}" if number < 9 else "/plain"
            self.reply(
                b"redirect body", "text/plain", status=302, Location=target,
                **{"Set-Cookie": "session=fixture; Path=/"},
            )
        elif self.path.startswith("/nav/"):
            self.navigation_fixture()
        elif self.path.startswith("/browse/"):
            self.browsing_fixture()
        elif self.path == "/file-redirect":
            self.reply(b"", "text/plain", status=302, Location="file:///etc/hostname")
        elif self.path == "/pages/deep/index.html":
            self.fixture("structured.html")
        elif self.path == "/base":
            self.fixture("base.html")
        elif self.path == "/articles":
            self.fixture("articles.html")
        elif self.path == "/interactive":
            content = (
                '<h1>Reader heading</h1><p>Ordinary [1] and '
                '<a href="/plain">linked words with a long label fitting multiple lines</a>'
                '</p><p>中文 日本語 한국어 cafe\u0301</p>'
                + ''.join(f'<p>Entry {number:02d} with enough words for wrapping.</p>'
                          for number in range(1, 13))
                + '<pre>  code indent\n    deeper</pre>'
            )
            self.reply(content.encode(), "text/html; charset=UTF-8", status=201)
        elif self.path == "/malformed":
            self.fixture("malformed.html")
        elif self.path == "/entity":
            body = (
                b'<!DOCTYPE html SYSTEM "http://127.0.0.1:'
                + str(self.server.server_port).encode()
                + b'/asset"><p>Local document</p>'
            )
            self.reply(body, "text/html")
        elif self.path == "/plain":
            self.reply("Hello, 世界\n".encode(), "Text/Plain; charset=UTF-8")
        elif self.path == "/html-controls":
            self.reply(b"<p>" + CONTROL_TEXT + b"</p>", "text/html; charset=UTF-8")
        elif self.path == "/plain-controls":
            self.reply(CONTROL_TEXT, "text/plain")
        elif self.path == "/legacy":
            self.reply("<p>日本語</p>".encode("shift_jis"), 'text/html; charset="Shift_JIS"')
        elif self.path == "/legacy-meta":
            self.reply('<meta charset="Shift_JIS"><p>日本語</p>'.encode("shift_jis"), "text/html")
        elif self.path == "/encoded-url":
            self.reply(
                '<p><a href="https://example.test/日本語%20page">absolute</a>'
                '<a href="/日本語%20page">relative</a></p>'.encode(),
                "text/html",
            )
        elif self.path == "/compressed":
            self.reply(compress(b"compressed\n"), "text/plain", **{"Content-Encoding": "gzip"})
        elif self.path == "/large":
            self.reply(LIMIT_BODY + b"x", "text/plain")
        elif self.path == "/large-compressed":
            self.reply(LARGE_ZIPPED, "text/plain", **{"Content-Encoding": "gzip"})
        elif self.path == "/at-limit":
            self.reply(LIMIT_BODY, "text/plain")
        elif self.path == "/pdf":
            self.reply(b"%PDF-1.7\x00\x01", "application/pdf")
        elif self.path == "/missing-type":
            self.reply(b"data\x00", None)
        elif self.path == "/empty":
            self.reply(b"", "text/html")
        elif self.path == "/blank":
            self.reply(b"\n\t  \r\n", "text/html")
        elif self.path == "/no-content":
            self.reply(b"", None, status=204)
        else:
            self.reply(b"Should not appear on stdout", "text/plain", status=404)

    def navigation_fixture(self):
        if self.path == "/nav/start":
            self.reply(b"", "text/plain", status=302, Location="/nav/site/a")
        elif self.path == "/nav/site/a":
            self.fixture("navigation.html")
        elif self.path == "/nav/site/a?mode=query":
            self.reply(b"<h1>Query destination</h1>", "text/html")
        elif self.path == "/nav/target/b":
            content = (
                '<h1>Page B</h1><p><a href="c">To Page C</a> '
                '<a href="/nav/site/d">To Page D</a></p>'
                + ''.join(f'<p>B reading position {number:02d}</p>' for number in range(20))
            )
            self.reply(content.encode(), "text/html")
        elif self.path == "/nav/target/c":
            count = self.server.requests[self.path]
            self.reply(f"<h1>Page C</h1><p>C visit {count}</p>".encode(), "text/html")
        elif self.path.startswith("/nav/site/d"):
            self.reply(b"<h1>Page D</h1>", "text/html")
        elif self.path == "/nav/status500":
            self.reply(b"<h1>Failed destination</h1>", "text/html", status=500)
        elif self.path == "/nav/slow":
            self.server.slow_started.set()
            self.connection.settimeout(5)
            try:
                if not self.connection.recv(1):
                    self.server.cancel_seen.set()
            except TimeoutError:
                pass
        elif self.path.startswith("/nav/chain/"):
            page = int(self.path.rsplit("/", 1)[1])
            self.reply(
                f'<h1>Chain page {page:02}</h1><a href="{page + 1}">Next page</a>'.encode(),
                "text/html",
            )
        elif self.path == "/nav/base":
            self.reply(b'<html><head><base href="/nav/target/"></head>'
                       b'<body><h1>Base page</h1><a href="b">Base link</a></body></html>',
                       "text/html")
        elif self.path == "/nav/forms":
            content = (
                f'<h1>URL forms</h1><p><a href="//127.0.0.1:{self.server.server_port}'
                '/nav/site/d?via=protocol">Protocol relative</a> '
                f'<a href="http://127.0.0.1:{self.server.server_port}/nav/site/d?via=absolute">'
                'HTTP absolute</a></p>'
            )
            self.reply(content.encode(), "text/html")
        else:
            self.reply(b"Failed destination", "text/plain", status=404)

    def browsing_fixture(self):
        address = urlsplit(self.path)
        if address.path == "/browse/reading":
            self.fixture("browsing.html")
        elif address.path == "/browse/spoof":
            self.reply(b'<a href="wabael://data?action=delete">Delete bookmarks</a>'
                       b'<a href="wabael://settings">Settings</a>', "text/html")
        elif address.path == "/browse/search":
            query = parse_qs(address.query).get("q", [""])[0]
            if query == "unavailable":
                self.reply(b"Search service temporarily unavailable", "text/plain", status=429)
            else:
                self.reply(b'<title>Search fixture</title><p><a href="/browse/reading">'
                           b'Reading result</a></p>', "text/html")
        elif address.path == "/browse/background":
            self.server.background_started.set()
            self.server.background_release.wait(5)
            self.reply(b"<title>Async Result</title><p>Background document</p>", "text/html")
        elif address.path.startswith("/browse/large/"):
            name = address.path.rsplit("/", 1)[1]
            visit = self.server.requests[self.path]
            prefix = f"Large {name} visit {visit}\nSaved row\n".encode()
            self.reply(prefix + b"text " * (900 * 1024), "text/plain")
        else:
            self.reply(b"Missing browsing destination", "text/plain", status=404)

    def fixture(self, filename):
        self.reply((FIXTURES / filename).read_bytes(), "text/html")

    def reply(self, data, media_type, status=200, **headers):
        self.send_response(status)
        if media_type is not None:
            self.send_header("Content-Type", media_type)
        self.send_header("Content-Length", str(len(data)))
        for name, value in headers.items():
            self.send_header(name, value)
        self.end_headers()
        try:
            self.wfile.write(data)
        except (BrokenPipeError, ConnectionResetError):
            # The client can abort early after hitting its body size limit.
            pass


def start_server(test_case, tls_context=None):
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    server.requests = Counter()
    server.headers_seen = {}
    server.slow_started = Event()
    server.cancel_seen = Event()
    server.background_started = Event()
    server.background_release = Event()
    if tls_context is not None:
        server.socket = tls_context.wrap_socket(server.socket, server_side=True)
    thread = Thread(target=server.serve_forever, daemon=True)
    thread.start()
    test_case.addClassCleanup(server.server_close)
    test_case.addClassCleanup(thread.join)
    test_case.addClassCleanup(server.shutdown)
    return server


class BrowserTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.server = start_server(cls)
        cls.url = f"http://127.0.0.1:{cls.server.server_port}"

    def run_browser(self, *args):
        result = subprocess.run(
            [BINARY, *args], capture_output=True, timeout=35, env=ENVIRONMENT, check=False
        )
        self.assertNotIn(b"AddressSanitizer", result.stderr)
        self.assertNotIn(b"LeakSanitizer", result.stderr)
        self.assertNotIn(b"runtime error:", result.stderr)
        return result

    def success(self, argument):
        result = self.run_browser(argument)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, b"")
        return result.stdout

    def failure(self, argument, message):
        result = self.failed_request(argument)
        self.assertIn(message, result.stderr)

    def failed_request(self, argument):
        result = self.run_browser(argument)
        self.assertGreater(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, b"")
        return result

    def test_cli_options(self):
        for flag in ("--help", "-h"):
            self.assertIn(b"Usage:", self.success(flag))
        for flag in ("--version", "-v"):
            self.assertEqual(self.success(flag), b"WabAEL 1.0.1\n")
        self.assertIn(b"Usage:", self.run_browser().stderr)
        self.failure("--bad", b"Usage:")

    def test_custom_search_arguments_and_noninteractive_home(self):
        template = self.url + "/browse/search?q={query}"
        result = self.run_browser("--dump", "--search-url", template, "--search", "中文 +&")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn(b"Reading result [1]", result.stdout)
        self.assertGreater(self.server.requests["/browse/search?q=%E4%B8%AD%E6%96%87%20%2B%26"], 0)
        self.assertNotIn(b"\x1b", result.stdout)

        rejected = self.run_browser("--search-url", self.url + "/{query}", "--search", "test")
        self.assertNotEqual(rejected.returncode, 0)
        self.assertIn(b"invalid search URL template", rejected.stderr)
        self.assertEqual(rejected.stdout, b"")
        home = self.run_browser()
        self.assertIn(b"Usage:", home.stderr)
        self.assertEqual(home.stdout, b"")

    def test_structured_html_and_redirect_base(self):
        output = self.success(self.url + "/redirect").decode()
        for snippet in (
            "Fixture title\n\nExample heading\n\n",
            'A paragraph with 中文、日本語 😀 & < > " \xa0 text.\nSecond line.\n\nAfter two breaks.',
            "3. First\n  - Nested\n  - Second nested\n4. Second",
            "int main(void) {\n    return 0;\n}",
            "  Indented quote\n  Second quote line",
            "| Name | Value |\n| Alpha | 42 |",
            "----------------",
            "About [1], Part [2], external ftp, and image description.",
            f"Links:\n[1] {self.url}/pages/about?q=1&x=2\n[2] {self.url}/pages/deep/index.html#part",
        ):
            self.assertIn(snippet, output)
        self.assertNotIn("ignored", output)
        self.assertNotIn("redirect body", output)
        self.assertEqual(self.server.requests["/asset"], 0)
        headers = self.server.headers_seen["/pages/deep/index.html"]
        self.assertEqual(headers["User-Agent"], "WabAEL/1.0.1")
        self.assertIn("gzip", headers["Accept-Encoding"])
        self.assertIsNone(headers["Cookie"])

    def test_articles_and_containers(self):
        output = self.success(self.url + "/articles").decode()
        self.assertIn("Header\n\nNav\n\nLatest articles\n\n", output)
        self.assertIn("2026-12-12 文章一 [1]\n\n2026-12-08 次の記事 [2]\n\n"
                      "2026-12-01 Article C [3]", output)
        self.assertIn("Nested title [4]\n\nNext title [5]", output)
        self.assertIn("Read plain [1] with one [6] and two [7] here.", output)
        self.assertIn("Left right\n\nFooter", output)
        self.assertNotIn("\n\n\n", output)

    def test_explicit_dump_and_pipe(self):
        url = self.url + "/redirect"
        normal = self.success(url)
        for option in ("--dump", "-d"):
            result = self.run_browser(option, url)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stderr, b"")
            self.assertEqual(result.stdout, normal)
        producer = subprocess.Popen([BINARY, url], stdout=subprocess.PIPE,
                                    stderr=subprocess.PIPE, env=ENVIRONMENT)
        with producer:
            result = subprocess.run(["cat"], stdin=producer.stdout, capture_output=True,
                                    timeout=35, check=True)
            producer.stdout.close()
            _, errors = producer.communicate(timeout=35)
        self.assertEqual(producer.returncode, 0, errors)
        self.assertEqual(errors, b"")
        self.assertEqual(result.stdout, normal)

    def test_navigation_fixture_dumps_only_supported_targets(self):
        result = self.run_browser("--dump", self.url + "/nav/start")
        self.assertEqual(result.returncode, 0, result.stderr)
        output = result.stdout.decode()
        self.assertIn("Unsupported file Unsupported script Unsupported FTP Unsupported data", output)
        self.assertIn(f"[14] {self.url}/file-redirect", output)
        self.assertNotIn("javascript:", output)
        self.assertNotIn("file://", output)
        self.assertNotIn("data:", output)
        self.assertNotIn("ftp://", output)

    def test_html_base_element(self):
        output = self.success(self.url + "/base").decode()
        for link in (
            "/reference/intro",
            "/reference/sub/page%20two",
            "/reference/sub/?view=1",
            "/reference/sub/",
        ):
            self.assertIn(self.url + link + "\n", output)

    def test_html_entities_are_not_loaded(self):
        self.assertEqual(self.success(self.url + "/entity"), b"Local document\n")
        self.assertEqual(self.server.requests["/asset"], 0)

    def test_invalid_urls(self):
        for url in ("", "https://", "http:///example.test", "file:///etc/hostname",
                    "ftp://example.test", "mailto:hi@example.test", "example .test", "/path",
                    "https://example.test\x1b", "http://host:99999"):
            with self.subTest(url=url):
                self.failure(url, b"invalid HTTP or HTTPS URL")

    def test_malformed_and_empty_html(self):
        output = self.success(self.url + "/malformed")
        for snippet in (b"Recovered", b"Open heading", b"Paragraph one", b"Paragraph two", b"- Second"):
            self.assertIn(snippet, output)
        for path in ("/empty", "/blank", "/no-content"):
            self.assertEqual(self.success(self.url + path), b"")

    def test_legacy_html_encoding(self):
        for path in ("/legacy", "/legacy-meta"):
            with self.subTest(path=path):
                self.assertEqual(self.success(self.url + path), "日本語\n".encode())

    def test_link_url_encoding(self):
        output = self.success(self.url + "/encoded-url").decode()
        suffix = "/%e6%97%a5%e6%9c%ac%e8%aa%9e%20page"
        self.assertIn(f"https://example.test{suffix}\n", output.lower())
        self.assertIn(f"{self.url}{suffix}\n", output.lower())

    def test_plain_text_and_gzip(self):
        self.assertEqual(self.success(self.url + "/plain"), "Hello, 世界\n".encode())
        self.assertEqual(self.success(self.url + "/compressed"), b"compressed\n")

    def test_terminal_controls(self):
        expected = "startred-end! café\n".encode()
        self.assertEqual(self.success(self.url + "/plain-controls"), expected)
        self.assertEqual(self.success(self.url + "/html-controls"), expected)

    def test_body_limit(self):
        self.assertEqual(len(self.success(self.url + "/at-limit")), MAX_BODY)
        for path in ("/large", "/large-compressed"):
            with self.subTest(path=path):
                self.failure(self.url + path, b"8 MiB limit")

    def test_http_errors_and_unsupported_types(self):
        self.failure(self.url + "/404", b"HTTP status 404")
        self.failure(self.url + "/pdf", b"unsupported response type: application/pdf")
        self.failure(self.url + "/missing-type", b"missing Content-Type")
        with socket.socket() as closed_socket:
            closed_socket.bind(("127.0.0.1", 0))
            port = closed_socket.getsockname()[1]
            result = self.failed_request(f"http://127.0.0.1:{port}")
            self.assertIn(result.stderr, (
                b"wabael: Could not connect to server\n",
                b"wabael: Couldn't connect to server\n",
            ))

    def test_redirect_limit_and_protocol(self):
        self.assertEqual(self.success(self.url + "/chain/0"), "Hello, 世界\n".encode())
        self.failure(self.url + "/limit-redirect", b"redirect")
        self.failure(self.url + "/file-redirect", b"protocol")

    def test_https_default_and_certificate_validation(self):
        with tempfile.TemporaryDirectory() as directory:
            key = Path(directory) / "key.pem"
            certificate = Path(directory) / "certificate.pem"
            subprocess.run(
                ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "1",
                 "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost",
                 "-keyout", key, "-out", certificate],
                check=True, capture_output=True,
            )
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(certificate, key)
        server = start_server(type(self), context)
        for prefix in ("https://", ""):
            self.failure(f"{prefix}localhost:{server.server_port}/plain", b"certificate")
        self.assertEqual(server.requests["/plain"], 0)


if __name__ == "__main__":
    unittest.main(verbosity=2)
