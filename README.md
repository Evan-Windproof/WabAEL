# WabAEL

**WabAEL — The Web, in its purest form.**

WabAEL is an independent, lightweight, text-only terminal browser for Linux.
It formats HTTP and HTTPS pages as readable text and lets you browse in a
single terminal view. “Wab” comes from Web, and “AEL” comes from the first
three letters of Aelthoren.

## Design Philosophy

WabAEL is Linux-first, text-only, and keyboard-first. Small C modules handle
fetching, parsing, rendering, layout, and navigation. The client collects no
telemetry, makes no automatic subresource requests, and keeps its browsing
state in memory.

## Navigation System

When stdin and stdout are terminals, WabAEL opens the reader and shows
loading progress while connecting. The interface displays the final URL,
HTTP status, reading position, and a compact navigation bar. Content
reflows with the terminal width. Windows smaller than 24 columns or seven
rows show a resize prompt, with quit and cancellation still available.

### Link Selection and Numbered Link Navigation

Tab and Shift+Tab cycle through a page's links, including links outside the
visible area. The selected link is highlighted through every wrapped line.
Its resolved target appears beneath the text. Use Left and Right to page
through longer targets in the preview. Enter follows the selected link.

To open a numbered link directly, type its number and press Enter. Backspace
edits the number and Esc cancels it. Same-page fragments jump to an HTML
`id` or legacy anchor `name` without another HTTP request.

### Back, Forward, and Reload

Use `[` and `]` to move backward and forward. Alt+Left and Alt+Right also
work with common terminal key encodings. History restores the logical reading
position and selected link. Opening a different page after moving backward
discards the forward branch. `r` reloads the current page from the network
and updates its existing history entry.

### Session History and In-memory Cache

The current session keeps up to 32 history entries and caches up to eight
inactive documents within a 16 MiB budget. The budget accounts for rendered
text, styles, link and anchor records, and their strings. When a cached
document is evicted, its history URL remains available for a fresh request.
The current document and its layout are managed separately from the cache.

### Request Cancellation

Esc cancels the active request. The original page remains visible until the
next page loads successfully. A failed or cancelled request keeps the
previous page, reading position, and history available. Ctrl+C or Q quits
and restores the terminal, including during a request.

### Keyboard Shortcuts

| Keys | Action |
| --- | --- |
| Tab, Shift+Tab | Select the next or previous link |
| Enter | Open the selected or numbered link |
| `0`–`9`, Backspace | Enter or edit a link number |
| Left, Right | Page through a long selected URL |
| Esc | Cancel link selection, number entry, or the current request |
| Alt+Left / `[`, Alt+Right / `]` | Go back or forward |
| `r` / `R` | Reload |
| Up / `k`, Down / `j` | Scroll up or down one line |
| Page Up / `b`, Page Down / Space | Scroll up or down one page |
| Home / `g`, End / `G` | Move to the top or bottom |
| `q`, `Q`, Ctrl+C | Quit and restore the terminal |

## Dump Mode

Pass `--dump` or `-d` to print one page and its numbered links to stdout.
WabAEL automatically uses dump mode when stdin or stdout is redirected.
Diagnostics go to stderr.

## Dependencies

- Runtime and development libraries: libcurl 7.62 or later, libxml2 2.9 or
  later, ncursesw, and a terminfo database. HTTPS uses the system CA store.
- Build tools: a C17 compiler, GNU Make, and pkg-config.
- Offline tests: Python 3, the OpenSSL command-line tool, and Linux PTY support.

On Arch Linux:

```sh
sudo pacman -S base-devel pkgconf curl libxml2 ncurses ca-certificates python openssl
```

On Debian or Ubuntu:

```sh
sudo apt install build-essential pkg-config libcurl4-openssl-dev libxml2-dev libncurses-dev ca-certificates python3 openssl
```

## Build and Usage

```sh
make
./build/wabael https://example.com
./build/wabael --dump example.com
./build/wabael https://example.com | less
./build/wabael https://example.com > page.txt
./build/wabael --help
./build/wabael --version
```

An omitted scheme defaults to HTTPS. Use `make install` to install to
`/usr/local/bin` and `make uninstall` to remove it. Both accept `PREFIX` and
`DESTDIR`. Set `CC`, `CFLAGS`, `CPPFLAGS`, and `LDFLAGS` as needed.

```sh
make test
make debug
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  make BUILD_DIR=build/debug test
```

`make clean` removes the default and debug builds.

## Current Limitations

The browser starts from a URL and follows links in a single terminal view.
History and caching last for the session. When an evicted document changes
between visits, WabAEL restores the nearest available reading position.
Alt-arrow support varies by terminal, and the bracket shortcuts work
independently of the Alt encodings.

Rendering accepts `text/html`, `application/xhtml+xml`, and `text/plain`.
XHTML is processed as HTML. Plain text is treated as UTF-8 and invalid
bytes are replaced or filtered. The active locale determines character
widths, which can differ from the terminal font for ambiguous-width
symbols, long combining sequences, or joined emoji.

## Development Status

WabAEL is at Phase 3, version `0.3.0-dev`. The build, offline tests, PTY
tests, and sanitizer tests were verified on Debian 13 with GCC 14.2,
libcurl 8.14.1, libxml2 2.9.14, and ncursesw 6.5. A live GitHub HTTPS
session loaded successfully. Example Domain, evanwindproof.top, ArchWiki,
kernel.org, and Wikipedia returned receive errors in the development
environment. The public source for the personal website was served locally
to verify navigation between its home page, technology blog, and an article.

See [Architecture](docs/ARCHITECTURE.md) for the data flow and ownership rules.

## License

WabAEL is licensed under the GNU General Public License, version 3. See
[LICENSE](LICENSE) for the full text.
