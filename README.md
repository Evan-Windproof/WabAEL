# WabAEL

**WabAEL — The Web, in its purest form.**

WabAEL is an independent, lightweight, text-only terminal browser for Linux.
It fetches one page at a time and formats it as readable text. “Wab” comes
from Web, and “AEL” comes from the first three letters of Aelthoren.

## Design Philosophy

WabAEL is Linux-first, text-only, and keyboard-first. Small C modules handle
fetching, parsing, rendering, layout, and the terminal interface. The client
collects no telemetry, saves no browsing data, and makes no automatic
subresource requests.

## Phase 2 Features

- Full-screen terminal reader with a fixed header, final URL, HTTP status,
  reading position, and shortcut bar.
- Scrollable content and automatic wrapping based on terminal display columns.
  Resizing preserves the document position where possible, without fetching
  the page again.
- Bold headings and numbered links styled by the renderer. Links use a
  terminal color when available and underline otherwise. The link list
  remains visible at the end of the document.
- HTTP and HTTPS with certificate and hostname verification, up to ten
  redirects, automatic decompression, a ten-second connection timeout, and
  a thirty-second total request timeout. The decoded response limit is 8 MiB.
- HTML and plain-text output with terminal control characters filtered.
  Dated article groups and adjacent block elements have readable boundaries,
  while inline links remain in the surrounding text.

## Terminal Interface

When both stdin and stdout are terminals, WabAEL opens the reader after the
page loads. The content reflows to the window width. The status bar reports
the actual HTTP response code and final protocol, along with the visible
line range and reading progress when space permits. A window smaller than
24 columns or 7 rows shows a resize prompt. The quit keys work at any size.

### Keyboard Shortcuts

| Keys | Action |
| --- | --- |
| ↑ / `k`, ↓ / `j` | Scroll up or down one line |
| Page Up / `b`, Page Down / Space | Scroll up or down one page |
| Home / `g`, End / `G` | Move to the top or bottom |
| `q`, `Q`, Ctrl+C | Quit and restore the terminal |

## Dump Mode

Pass `--dump` or `-d` to print the document and numbered links to stdout.
WabAEL also uses this mode automatically when stdin or stdout is a pipe,
file, or other noninteractive input or output. Diagnostics go to stderr.

## Dependencies

- Runtime and development libraries: libcurl 7.62 or later, libxml2 2.9 or
  later, and ncursesw with a terminfo database. HTTPS uses the system CA
  certificate store.
- Build tools: a C17 compiler, GNU Make, and pkg-config.
- Offline tests: Python 3, the OpenSSL command-line tool, and Linux PTY support.
  The browser executable runs independently of these testing tools.

On Arch Linux:

```sh
sudo pacman -S base-devel pkgconf curl libxml2 ncurses ca-certificates python openssl
```

On Debian or Ubuntu:

```sh
sudo apt install build-essential pkg-config libcurl4-openssl-dev libxml2-dev libncurses-dev ca-certificates python3 openssl
```

## Build Instructions

```sh
make
make test
make debug
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  make BUILD_DIR=build/debug test
```

`make` creates `build/wabael`. The sanitizer build creates
`build/debug/wabael` with AddressSanitizer and UndefinedBehaviorSanitizer.
`make test` runs the layout tests, loopback HTTP/HTTPS tests, and PTY tests.
`make clean` removes the default and debug builds.

Set `CC`, `CFLAGS`, `CPPFLAGS`, and `LDFLAGS` on the Make command line
as needed. `make install` installs to `/usr/local/bin`. Both `install` and
`uninstall` accept `PREFIX` and `DESTDIR`.

## Usage

```sh
./build/wabael https://example.com
./build/wabael --dump example.com
./build/wabael https://example.com > page.txt
./build/wabael https://example.com | less
./build/wabael --help
./build/wabael --version
```

After installation, use `wabael` directly. An omitted scheme defaults to HTTPS.
A failed request or unsupported media type returns a nonzero status.

## Current Limitations

This release reads one page at a time. Link navigation, interactive address
entry, and browser history are planned for later phases.

Rendering accepts `text/html`, `application/xhtml+xml`, and `text/plain`.
XHTML is processed as HTML. Plain text is treated as UTF-8, with invalid
bytes replaced or filtered. Unicode column widths come from the active locale
and can differ from the terminal's font, particularly for ambiguous-width
symbols, long combining sequences, and joined emoji. Preformatted text
retains its original spacing, while long lines can wrap visually. Rendering
uses simple tables and omits very deep DOM content.

## Development Status

WabAEL is at Phase 2, version `0.2.0-dev`. The Phase 2 build and tests were
verified on Debian 13 with GCC 14.2, libcurl 8.14.1, libxml2 2.9.14, and
ncursesw 6.5. The suite also passed under AddressSanitizer,
UndefinedBehaviorSanitizer, and leak detection. GitHub loaded in a live
HTTPS PTY session. Example Domain, evanwindproof.top, ArchWiki, kernel.org,
and Wikipedia returned receive errors in the restricted development
environment. The article-list regression was reproduced with the public site
source served over loopback and verified with a local fixture.

See [Architecture](docs/ARCHITECTURE.md) for the module boundaries and
ownership rules.

## License

WabAEL is licensed under the GNU General Public License, version 3. See
[LICENSE](LICENSE) for the full text.
