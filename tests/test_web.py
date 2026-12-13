#!/usr/bin/env python3
"""Drive forms, cookies, authentication and downloads through the real PTY."""

import base64
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import re
import ssl
import subprocess
import tempfile
from threading import Thread
import time
import unittest
from urllib.parse import urlsplit

from test_cli import ENVIRONMENT
import test_profile

FORM = """<!doctype html><title>Form fixture</title>
<a href="/ordinary">Ordinary</a>
<form id="demo" action="/received?replace=1#result">
<label for="user">Username</label><input id="user" name="user" maxlength="4">
<input type="hidden" name="csrf" value="hidden-token">
<fieldset disabled><legend><input name="legend" value="preserved"></legend>
<input name="disabled" value="omit"></fieldset>
<input type="checkbox" name="check" value="on"> Check
<input type="radio" name="radio" value="first" checked>
<input type="radio" name="radio" value="second">
<select multiple name="lang"><optgroup label="Languages"><option value="en" selected>English</option>
<option value="zh">Chinese</option></optgroup></select>
<textarea name="notes"></textarea><input name="read" readonly value="unchanged">
<button name="go" value="yes">Send</button><button type="reset">Reset</button>
</form><input form="demo" name="outside" value="é">"""
PASSWORD_FORM = """<title>Password form</title><form method="{method}" action="{action}">
<input name="pass" type="password" value="DoNotPrint" required>
<button name="send" value="yes">Sign in</button></form>"""
DATA = b"\x00WabAEL\xff" * 4000
SECRET = "local-password-only"


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def reply(self, content, mime="text/html; charset=UTF-8", status=200, **headers):
        payload = content.encode() if isinstance(content, str) else content
        self.send_response(status)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(payload)))
        for name, value in headers.items():
            if isinstance(value, str):
                value = [value]
            for item in value:
                self.send_header(name.replace("_", "-"), item)
        self.end_headers()
        try:
            self.wfile.write(payload)
        except (ConnectionResetError, BrokenPipeError, ssl.SSLError):
            pass

    def do_POST(self):
        body = self.rfile.read(int(self.headers["Content-Length"]))
        self.server.events.append(("POST", self.path, dict(self.headers), body))
        if self.path.startswith("/redirect/"):
            code = int(self.path.split("/")[-1])
            self.reply("", status=code, Location="/received")
        elif self.path == "/cross":
            self.reply("", status=307, Location=self.server.other + "/received")
        else:
            self.reply("<title>Submission received</title><p id=result>POST result</p>")

    def do_GET(self):
        self.server.events.append(("GET", self.path, dict(self.headers), b""))
        path = urlsplit(self.path).path
        if path == "/form":
            self.reply(FORM)
        elif path == "/post":
            self.reply(PASSWORD_FORM.format(method="post", action="/received"))
        elif path == "/validate":
            self.reply("""<title>Required and Reset</title><form action="/received">
                       <input type="text" name="text" required><button>Send</button>
                       <button type="reset">Reset fields</button></form>""")
        elif path == "/unsupported":
            self.reply("""<title>File form</title><form action="/received">
                       <input type="file" name="upload"><button>Send</button></form>""")
        elif path == "/getpass":
            self.reply(PASSWORD_FORM.format(method="get", action="/received"))
        elif path.startswith("/post-"):
            self.reply(PASSWORD_FORM.format(method="post", action="/redirect/" + path[6:]))
        elif path == "/postcross":
            self.reply(PASSWORD_FORM.format(method="post", action="/cross"))
        elif path == "/received":
            self.reply("<title>Submission received</title><p id=result>GET result</p>")
        elif path == "/transport":
            self.reply("", status=302, Location=self.server.other + "/ordinary")
        elif path == "/discard":
            self.reply(b"x" * (8 * 1024 * 1024 + 1), status=302, Location="/ordinary")
        elif path == "/metadata":
            self.reply("metadata", Content_Disposition="inline; " + "a" * 2100)
        elif path == "/nodes":
            self.reply("<p>text</p>" * 100001)
        elif path == "/safe-display":
            self.reply('<p>中文\u202eabc\u2069</p><a href="https://u:sample-secret@example.org/">link</a>')
        elif path == "/form-limit":
            self.reply("<title>Resource check</title><form><button>Submit</button>" +
                       '<input type="hidden" name="item">' * 512 + "</form>")
        elif path == "/cookie":
            self.reply('<title>Cookie set</title><a href="/show">Same origin</a>'
                       f'<a href="{self.server.other}/show">Other origin</a>',
                       Set_Cookie=["id=private-value; Path=/;", "wrong=other; Path=/only",
                                   "secure=private; Path=/; Secure",
                                   "gone=value; Path=/; Max-Age=0",
                                   "public=bad; Domain=com"])
        elif path == "/update-cookie":
            self.reply("<title>Cookie updated</title>",
                       Set_Cookie=["id=new; Path=/", "gone=old; Max-Age=0"])
        elif path == "/remove-cookie":
            self.reply("<title>Cookie removed</title>", Set_Cookie="id=; Path=/; Max-Age=0")
        elif path.startswith("/more-cookies/"):
            batch = int(path.split("/")[-1])
            self.reply(f"<title>Cookie batch {batch}</title>",
                       Set_Cookie=[f"key{batch}-{i}=value; Path=/scope/" for i in range(48)])
        elif path == "/show":
            self.reply("<title>Cookie echo</title><p>" + self.headers.get("Cookie", "Cookie absent") + "</p>")
        elif path == "/auth":
            token = base64.b64encode(f"sample:{SECRET}".encode()).decode()
            if self.headers.get("Authorization") == f"Basic {token}":
                self.reply("<title>Signed in</title><p>Protected response</p>")
            else:
                self.reply("", status=401, WWW_Authenticate='Digest realm="other, realm", nonce="fixture", '
                                'Basic realm="local realm", charset="UTF-8"')
        elif path == "/files":
            self.reply('<title>Files</title><a href="/payload">Attachment</a>'
                       '<a href="/slow.bin">Slow</a><a href="/huge.bin">Oversize</a>'
                       '<a href="/broken.bin">Broken</a><a href="/bad.bin">Bad filename</a>'
                       '<a href="/stream.bin">32 MiB stream</a>')
        elif path == "/payload":
            self.reply(DATA, "application/octet-stream",
                       Content_Disposition="attachment; filename=old.bin; filename*=UTF-8''%E4%B8%AD.bin")
        elif path == "/bad.bin":
            self.reply(DATA, "application/octet-stream",
                       Content_Disposition='attachment; filename="../../escape.bin"')
        elif path == "/huge.bin":
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", "5242880")
            self.end_headers()
        elif path == "/broken.bin":
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", "4096")
            self.end_headers()
            self.wfile.write(b"partial")
        elif path in ("/slow.bin", "/stream.bin"):
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            chunks = 512 if path == "/stream.bin" else 12
            block = b"x" * 65536
            self.send_header("Content-Length", str(chunks * len(block)))
            self.end_headers()
            try:
                for _ in range(chunks):
                    self.wfile.write(block)
                    time.sleep(.004 if path == "/stream.bin" else .15)
            except (ConnectionResetError, BrokenPipeError):
                pass
        else:
            self.reply("<title>Ordinary</title><p>Ordinary page</p>")


class WebTests(unittest.TestCase):
    terminal = test_profile.ProfileTests.terminal
    configure = test_profile.ProfileTests.configure
    replace_input = test_profile.ProfileTests.replace_input
    dump = test_profile.ProfileTests.dump
    menu = test_profile.ProfileTests.menu

    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory(prefix="wabael-test-tls-")
        cls.addClassCleanup(folder.cleanup)
        cls.cert = Path(folder.name) / "cert.pem"
        key = cls.cert.with_name("key.pem")
        subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                        "-keyout", str(key), "-out", str(cls.cert), "-days", "2",
                        "-subj", "/CN=localhost", "-addext", "subjectAltName=IP:127.0.0.1"],
                       check=True, capture_output=True)
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.load_cert_chain(cls.cert, key)
        servers = []
        for protocol in ("http", "http", "https"):
            server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
            server.events = []
            if protocol == "https":
                server.socket = tls.wrap_socket(server.socket, server_side=True)
            Thread(target=server.serve_forever, daemon=True).start()
            cls.addClassCleanup(server.server_close)
            cls.addClassCleanup(server.shutdown)
            servers.append((server, f"{protocol}://127.0.0.1:{server.server_port}"))
        (cls.http, cls.url), (cls.peer, cls.peer_url), (cls.https, cls.secure) = servers
        cls.http.other = cls.peer.other = cls.https.other = cls.peer_url

    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="wabael-web-")
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.config = self.root / "config/wabael/config.ini"
        self.downloads = self.root / "Downloads"
        self.env = {
            **ENVIRONMENT, "HOME": str(self.root), "SSL_CERT_FILE": str(self.cert),
            **{f"XDG_{name.upper()}_HOME": str(self.root / name)
               for name in ("config", "data", "state")},
        }
        for server in (self.http, self.peer, self.https):
            server.events.clear()

    def test_display_limits_and_transport(self):
        for target, message in ((self.secure + "/transport", "downgrade"),
                                (self.url + "/discard", "discarded response"),
                                (self.url + "/metadata", "header limit"),
                                (self.url + "/nodes", "unable to parse")):
            result = self.dump(target)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(message, result.stderr)
        self.assertFalse(self.peer.events)
        result = self.dump(self.url + "/safe-display")
        self.assertEqual(result.returncode, 0)
        self.assertIn("中文abc", result.stdout)
        self.assertIn("https://example.org/", result.stdout)
        self.assertNotIn("sample-secret", result.stdout)
        with self.terminal(self.url + "/form-limit") as ui:
            ui.wait_text("Submission disabled")
            ui.open_number(1)
            ui.wait_text("Unsupported form action")
            ui.key(b"q")

    def test_form_successful_controls_validation_and_get_url(self):
        with self.terminal(self.url + "/form") as ui:
            ui.wait_text("Form fixture")
            ui.key(b"\t")
            ui.wait_text("Link: " + self.url + "/ordinary")
            ui.key(b"\t\r")
            ui.wait_text("Username:")
            ui.paste("中文abcd")
            ui.key(b"\r")
            ui.wait_text("ab")
            ui.open_number(4)
            ui.open_number(6)
            ui.open_number(7)
            ui.wait_text("Option 1/2")
            ui.key(b"\x1bOB \r")
            ui.open_number(8)
            ui.wait_text("Ctrl+O Newline")
            ui.paste("first\r\nsecond")
            ui.key(b"\r")
            ui.open_number(10)
            ui.wait_text("GET " + self.url + "/received")
            self.assertEqual(len(self.http.events), 1)
            ui.key(b"n")
            ui.open_number(10)
            ui.wait_text("GET " + self.url + "/received")
            ui.key(b"y")
            ui.wait_text("GET result")
            self.assertEqual(self.http.events[1][1], "/received?user=%E4%B8%AD%E6%96%87ab"
                             "&csrf=hidden-token&legend=preserved&check=on&radio=second&lang=en&lang=zh"
                             "&notes=first%0D%0Asecond&read=unchanged&go=yes&outside=%C3%A9")
            ui.key(b"q")

    def test_required_reset_unsupported_and_tab_state(self):
        with self.terminal(self.url + "/validate") as ui:
            ui.wait_text("Required and Reset")
            ui.open_number(2)
            ui.wait_text("required form field is missing")
            ui.key(b"\t\r")
            ui.wait_text("text:")
            self.replace_input(ui, "kept-in-this-tab")
            ui.wait_text("kept-in-this-tab")
            ui.key(b"t")
            ui.wait_text("wabael://home")
            ui.open_address(self.url + "/validate")
            ui.wait_text("Required and Reset")
            ui.open_number(2)
            ui.wait_text("required form field is missing")
            ui.key(b"{")
            ui.wait_text("kept-in-this-tab")
            ui.open_number(3)
            ui.wait_text("Form reset")
            ui.open_number(2)
            ui.wait_text("required form field is missing")
            ui.open_address(self.url + "/unsupported")
            ui.wait_text("File form")
            ui.open_number(2)
            ui.wait_text("unsupported control")
            ui.key(b"q")
        self.assertEqual([event[1] for event in self.http.events], ["/validate", "/validate", "/unsupported"])

    def password(self, ui, send=True):
        ui.wait_text("Password form")
        ui.open_number(1)
        ui.wait_text("Password:")
        ui.paste(SECRET)
        ui.wait_text("*" * len(SECRET))
        self.assertNotIn(SECRET, ui.screen.text())
        ui.key(b"\r")
        if send:
            ui.open_number(2)

    def test_post_and_basic_constraints(self):
        self.configure("[privacy]\nsave_history = true\nsave_session = true\n")
        for base, path, message in (
            (self.url, "/post", "Passwords require HTTPS"),
            (self.secure, "/getpass", "Password submission via GET blocked"),
        ):
            with self.terminal(base + path) as ui:
                self.password(ui)
                ui.wait_text(message)
                ui.key(b"q")
        with self.terminal(self.secure + "/post") as ui:
            self.password(ui, send=False)
            ui.open_number(2)
            ui.wait_text("POST " + self.secure)
            ui.key(b"y")
            ui.wait_text("POST result")
            ui.key(b"r")
            ui.wait_text("Reload requires a new submission")
            ui.key(b"y")
            ui.wait_text("Password form")
            ui.key(b"]")
            ui.wait_text("Request was not replayed")
            ui.key(b"q")
        posts = [event for event in self.https.events if event[0] == "POST"]
        self.assertEqual(len(posts), 1)
        self.assertEqual(posts[0][3], f"pass={SECRET}&send=yes".encode())
        self.assertEqual(posts[0][2]["Content-Type"], "application/x-www-form-urlencoded")
        for path in self.root.rglob("*.tsv"):
            self.assertNotIn(SECRET, path.read_text())
            self.assertNotIn("/received", path.read_text())

    def test_redirect_methods_and_cross_origin_post(self):
        for code in (301, 302, 303, 307, 308):
            with self.terminal(self.secure + f"/post-{code}") as ui:
                self.password(ui)
                ui.wait_text("POST " + self.secure)
                ui.key(b"y")
                ui.wait_text("GET result" if code < 307 else "POST result")
                ui.key(b"q")
        self.assertEqual([event[0] for event in self.https.events if event[1] == "/received"],
                         ["GET", "GET", "GET", "POST", "POST"])
        with self.terminal(self.secure + "/postcross") as ui:
            self.password(ui)
            ui.wait_text("POST " + self.secure)
            ui.key(b"y")
            ui.wait_text("cross-origin redirect blocked")
            ui.key(b"q")
        self.assertEqual(self.peer.events, [])

    def test_https_basic_auth_and_page_info(self):
        with self.terminal() as ui:
            ui.wait_text("WabAEL")
            ui.open_address(self.url + "/auth")
            ui.wait_text("Basic authentication requires HTTPS")
            ui.key(b"q")
        self.assertNotIn("Authorization", self.http.events[0][2])
        with self.terminal() as ui:
            ui.wait_text("WabAEL")
            ui.open_address(self.secure + "/auth?token=redact-me")
            ui.wait_text("U to sign in")
            ui.key(b"U")
            ui.wait_text("Username:")
            self.assertIn("local realm", ui.screen.text())
            ui.key(b"\x1b")
            self.assertEqual(len(self.https.events), 1)
            ui.key(b"U")
            ui.wait_text("Username:")
            self.replace_input(ui, "sample")
            ui.wait_text("Password:")
            ui.paste(SECRET)
            ui.wait_text("*" * len(SECRET))
            self.assertNotIn(SECRET, ui.screen.text())
            ui.key(b"\r")
            ui.wait_text("Protected response")
            ui.key(b"i")
            ui.wait_text("Server certificate verified")
            self.assertNotIn("redact-me", ui.screen.text())
            self.assertNotIn("Authorization", ui.screen.text())
            ui.key(b"q")
        self.assertEqual(len(self.https.events), 2)
        self.assertTrue(self.https.events[1][2]["Authorization"].startswith("Basic "))
        result = self.dump(self.secure + "/auth")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Basic authentication required", result.stderr)

    def test_cookie_modes_scope_and_clear(self):
        clear = self.menu("data", "Clear session cookies")
        # Give the HTTP fixture two distinct DNS names through a local proxy.
        # libcurl grants localhost an explicit Secure-cookie exception.
        origin = "http://cookie.test"
        self.env.update(http_proxy=self.url, NO_PROXY="127.0.0.1", no_proxy="127.0.0.1")
        self.http.other = "http://different.test"
        self.addCleanup(setattr, self.http, "other", self.peer_url)
        with self.terminal(origin + "/cookie", "--private") as ui:
            ui.wait_text("Cookie set")
            ui.open_number(1)
            ui.wait_text("id=private-value")
            self.assertNotIn("secure=private", ui.screen.text())
            ui.key(b"[")
            ui.wait_text("Cookie set")
            ui.open_number(2)
            ui.wait_text("Cookie absent")
            ui.key(b"D")
            ui.wait_text("Cookies: session")
            ui.open_number(clear)
            ui.wait_text("This may sign you out")
            ui.key(b"y")
            ui.wait_text("Session cookies cleared")
            ui.open_address(origin + "/show")
            ui.wait_text("Cookie absent")
            ui.key(b"q")
        for flag in ((), ("--no-cookies",)):
            with self.terminal(origin + "/cookie", *flag) as ui:
                ui.wait_text("Cookie set")
                ui.open_number(1)
                ui.wait_text("Cookie absent" if flag else "id=private-value")
                ui.key(b"q")
        with self.terminal(self.secure + "/cookie") as ui:
            ui.wait_text("Cookie set")
            ui.open_number(1)
            ui.wait_text("secure=private")
            ui.key(b"q")
        self.assertEqual(list(self.root.iterdir()), [])

    def test_cookie_updates_and_budget(self):
        with self.terminal(self.url + "/cookie") as ui:
            ui.wait_text("Cookie set")
            ui.open_address(self.url + "/show")
            ui.wait_text("id=private-value")
            ui.open_address(self.url + "/update-cookie")
            ui.wait_text("Cookie updated")
            ui.open_address(self.url + "/show")
            ui.wait_text("id=new")
            ui.open_address(self.url + "/remove-cookie")
            ui.wait_text("Cookie removed")
            ui.open_address(self.url + "/show")
            ui.wait_text("Cookie echo")
            self.assertNotIn("id=new", ui.screen.text())
            self.assertNotIn("wrong=other", ui.screen.text())
            for batch in range(11):
                ui.open_address(self.url + f"/more-cookies/{batch}")
                ui.wait_text(f"Cookie batch {batch}")
            ui.key(b"D")
            ui.wait_text("Cookies: session (0 in memory)")
            ui.key(b"q")

    def test_attachment_filename_private_confirmation_and_no_overwrite(self):
        with self.terminal(self.url + "/files", "--private") as ui:
            ui.wait_text("Files")
            ui.open_number(1)
            ui.wait_text("Attachment requires download confirmation")
            self.assertFalse(self.downloads.exists())
            ui.key(b"W")
            ui.wait_text("中 .bin")
            ui.key(b"\r")
            ui.wait_text("File remains on disk")
            ui.key(b"y")
            ui.wait_text("Completed")
            path = self.downloads / "中.bin"
            self.assertEqual(path.read_bytes(), DATA)
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)
            ui.key(b"[")
            ui.wait_text("Files")
            ui.open_number(1)
            ui.wait_text("Attachment requires")
            ui.key(b"W\r")
            ui.wait_text("File remains")
            ui.key(b"y")
            ui.wait_text("Destination exists")
            self.assertEqual(path.read_bytes(), DATA)
            ui.key(b"q")
        self.assertEqual(list(self.downloads.iterdir()), [path])
        result = self.dump(self.url + "/payload")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("download confirmation", result.stderr)

    def test_download_retry_avoids_queries(self):
        self.configure("[downloads]\nconfirm_download = false\n")
        for suffix in ("", "?reference=example"):
            with self.terminal() as ui:
                ui.wait_text("Ctrl+L")
                ui.open_address(self.url + "/slow.bin" + suffix)
                ui.wait_text("W to download")
                ui.key(b"W\r")
                ui.wait_text("Downloading")
                ui.key(b"\x1b")
                ui.wait_text("Cancelled |")
                if suffix:
                    self.assertNotIn("Retry download", ui.screen.text())
                else:
                    ui.wait_text("Retry download")
                ui.key(b"q")
            self.assertEqual(list(self.downloads.iterdir()), [])

    def test_download_limit_cancel_failure_and_unsafe_paths(self):
        self.configure("[downloads]\nmax_file_size_mib = 1\nconfirm_download = false\n")
        outside = self.root / "actual"
        outside.mkdir()
        (self.root / "symlink").symlink_to(outside, target_is_directory=True)
        with self.terminal(self.url + "/files") as ui:
            ui.wait_text("Files")
            ui.key(b"\t\tW")
            ui.wait_text("slow.bin")
            ui.key(b"\r")
            ui.wait_text("Downloading")
            ui.key(b"\x1b")
            ui.wait_text("Download cancelled")
            self.assertEqual(list(self.downloads.iterdir()), [])
            ui.key(b"[")
            ui.wait_text("Files")
            ui.key(b"\tW")
            ui.wait_text("huge.bin")
            ui.key(b"\r")
            ui.wait_text("Download exceeds size limit")
            self.assertEqual(list(self.downloads.iterdir()), [])
            ui.key(b"[")
            ui.wait_text("Files")
            ui.key(b"\tW")
            ui.wait_text("broken.bin")
            ui.key(b"\r")
            ui.wait_text("Failed")
            self.assertEqual(list(self.downloads.iterdir()), [])
            ui.key(b"[")
            ui.wait_text("Files")
            ui.key(b"\r")
            ui.wait_text("W to download")
            ui.key(b"W")
            ui.wait_text("Save to:")
            self.assertIn("bad.bin", ui.screen.text())
            self.replace_input(ui, str(self.root / "symlink" / "bad.bin"))
            ui.wait_text("without symbolic links")
            ui.key(b"q")
        self.assertEqual(list(outside.iterdir()), [])

    def test_exit_cleans_active_download_and_xdg_path(self):
        user_dirs = self.root / "config/user-dirs.dirs"
        self.configure('XDG_DOWNLOAD_DIR="$HOME/Exports"\n', user_dirs)
        with self.terminal(self.url + "/files") as ui:
            ui.wait_text("Files")
            ui.key(b"\t\tW")
            ui.wait_text("/Exports/slow.bin")
            ui.key(b"\r")
            ui.wait_text("Download to:")
            ui.key(b"y")
            ui.wait_text("Downloading")
            ui.key(b"q")
        self.assertEqual(list((self.root / "Exports").iterdir()), [])

    def test_large_download_is_streamed(self):
        with self.terminal(self.url + "/files") as ui:
            ui.wait_text("Files")
            baseline = self.rss(ui.process.pid)
            ui.key(b"\x1b[ZW")
            ui.wait_text("Save to:")
            ui.key(b"\r")
            ui.wait_text("Download to:")
            ui.key(b"y")
            ui.wait_text("Downloading")
            peak = baseline
            deadline = time.monotonic() + 8
            while not (self.downloads / "stream.bin").exists() and time.monotonic() < deadline:
                peak = max(peak, self.rss(ui.process.pid))
                ui.drain(.04)
            ui.wait_text("Completed")
            path = self.downloads / "stream.bin"
            self.assertEqual(path.stat().st_size, 32 * 1024 * 1024)
            with path.open("rb") as downloaded:
                for block in iter(lambda: downloaded.read(65536), b""):
                    self.assertEqual(block, b"x" * len(block))
            if not os.environ.get("ASAN_OPTIONS"):
                self.assertLess(peak - baseline, 12 * 1024, (baseline, peak))
            print(f"streamed 32 MiB: baseline RSS {baseline} KiB, peak {peak} KiB")
            ui.key(b"q")

    @staticmethod
    def rss(pid):
        status = Path(f"/proc/{pid}/status").read_text()
        return int(re.search(r"^VmRSS:\s+(\d+)", status, re.M)[1])


if __name__ == "__main__":
    unittest.main(verbosity=2)
