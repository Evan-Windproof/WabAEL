# WabAEL

**WabAEL — The Web, in its purest form.**

WabAEL is an independent, lightweight, text-only terminal browser for Linux.
It formats HTTP and HTTPS pages as readable text. “Wab” comes from Web,
and “AEL” comes from the first three letters of Aelthoren.

## Built-in Homepage

Run `wabael` in an interactive terminal to open the local home page
(`wabael://home`). Press Enter or Ctrl+L to start typing. Open it again
with Alt+Home or `H`. New tabs start on the same home page. These pages
are generated in memory and need no network access.

## Interactive Address Bar

Ctrl+L opens the address editor. Ctrl+U clears the field so you can type or
paste a replacement. The editor supports UTF-8, horizontal scrolling, and
a visible cursor. Enter submits the field, and Esc restores the display
of the current page.

Enter an HTTP(S) URL, domain, IP address, or `localhost` to navigate.
An omitted scheme defaults to HTTPS. Enter `http://localhost:8080`
explicitly for a local HTTP service. Ordinary words are sent as a
search query. Use a question mark and space to force a search, for
example `? example.com documentation`. Unsupported URL schemes and
empty submissions produce a local error.

## Search Engine Integration

### DuckDuckGo Lite

The default provider uses `https://lite.duckduckgo.com/lite/?q={query}`.
Results use the same text renderer, link navigation, and history as other
pages. Network failures and HTTP errors appear in the status area.

### Custom Search Provider

The `--search-url` option replaces the provider for the current session.
Specify an HTTP(S) URL with one `{query}` placeholder in a query parameter
value. The browser percent-encodes the submitted UTF-8 query. The option
also works with `--search` when starting from the shell.

```sh
wabael --search-url 'https://search.example.org/search?q={query}'
wabael --search 'operating system development'
```

## Tabbed Browsing

Each tab retains its page, URL, title, history, reading position, selected
link, and find state. Closing the last tab opens a fresh home tab. The tab
strip appears when more than one tab is open.

There is one network transfer for the entire browser. Switching tabs lets
that request finish in the background. Closing the requesting tab cancels
it. While another tab is loading, an additional network action shows a
busy message and can be retried after the current request. Failed or
cancelled navigation preserves existing history and any previous page.

The browser supports up to 16 tabs and 32 history entries per tab. The tabs
share an LRU cache of eight inactive documents or 16 MiB, whichever is
reached first. The active document, current layout, find state, and cache
use a 64 MiB resident document-data budget. Transactional rendering and
layout may temporarily add a bounded candidate. Evicted documents keep
their history and are fetched again when needed.

## Find in Page

Press `/` or Ctrl+F to search the rendered text. The search uses the
document's logical text, so a phrase can match across a visual line wrap.
The current match is shown in reverse video and other visible matches are
underlined. Use `n` or `N` to cycle through matches. The query and current
match survive resize and tab switches. Find runs locally.

## Navigation and Dump Mode

Tab and Shift+Tab cycle through links. Enter opens the selected link. You
can also type a link number and press Enter, or use Shift+Enter or `T`
to open the selected link in a new tab. A same-page fragment can jump to
an HTML ID or legacy anchor without another request. Reload updates the
current history entry. Opening a new destination after going back drops
the forward branch.

Pass `--dump` or `-d` to print a single page and its numbered links to
stdout. Dump mode also applies when stdin or stdout is redirected.
Diagnostics go to stderr. Running without a URL or query outside a
terminal prints usage.

### Keyboard Shortcuts

| Keys | Action |
| --- | --- |
| Ctrl+L, Enter on Home | Focus the address field |
| Enter, Esc in an editor | Submit or cancel input |
| Left / Right in an editor | Move by one character |
| Home / Ctrl+A, End / Ctrl+E in an editor | Move to start or end |
| Backspace, Delete in an editor | Remove the previous or next character |
| Ctrl+U, Ctrl+W in an editor | Clear the field or delete the previous word |
| Alt+Home / `H` | Open the built-in home page |
| Ctrl+T / `t`, Ctrl+W / `x` | Open or close a tab |
| Ctrl+Tab / `}`, Ctrl+Shift+Tab / `{` | Select the next or previous tab |
| Alt+1–9 | Select a tab by number |
| Shift+Enter / `T` | Open the selected link in a new tab |
| `/` / Ctrl+F, `n` / `N` | Start find, then move to the next or previous match |
| Tab, Shift+Tab | Select the next or previous link |
| Enter | Open the selected or numbered link |
| `0`–`9`, Backspace | Enter or edit a link number |
| Left, Right with a link selected | Page through the link's URL preview |
| Esc | Cancel input, the current request, find, or link selection |
| Alt+Left / `[`, Alt+Right / `]` | Go back or forward |
| `r` / `R` | Reload |
| Up / `k`, Down / `j` | Scroll one line |
| Page Up / `b`, Page Down / Space | Scroll one page |
| Home / `g`, End / `G` | Move to the top or bottom |
| `q`, `Q` in browsing, Ctrl+C | Quit and restore the terminal |

## Privacy

An explicit DuckDuckGo search sends the submitted keywords to DuckDuckGo.
A custom provider receives the queries sent to it. Third-party services
can see the requests they receive. Address editing sends no suggestions,
and failed URL visits produce an error without generating a search.
WabAEL collects no telemetry and does not persist browsing history,
queries, cookies, or cached pages.

## Dependencies, Build, and Usage

- Runtime and development libraries: libcurl 7.62 or later, libxml2 2.9 or
  later, ncursesw, and terminfo. HTTPS uses the system CA store.
- Build tools: a C17 compiler, GNU Make, and pkg-config.
- Tests: Python 3, the OpenSSL command-line tool, and Linux PTY support.

On Arch Linux:

```sh
sudo pacman -S base-devel pkgconf curl libxml2 ncurses ca-certificates python openssl
```

On Debian or Ubuntu:

```sh
sudo apt install build-essential pkg-config libcurl4-openssl-dev libxml2-dev libncurses-dev ca-certificates python3 openssl
```

```sh
make
./build/wabael
./build/wabael https://example.com
./build/wabael --dump example.com
./build/wabael https://example.com | less
./build/wabael --help
```

Use `make install` and `make uninstall` with `PREFIX` and `DESTDIR` as
needed. `CC`, `CFLAGS`, `CPPFLAGS`, and `LDFLAGS` are configurable.

```sh
make test
make debug
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
  make BUILD_DIR=build/debug test
```

## Current Limitations

Terminal support for Ctrl+Tab, Shift+Enter, and Alt shortcuts varies.
Single-key alternatives are listed above. A terminal smaller than 24
columns or seven rows shows a resize prompt. Find applies locale-aware
single-character case conversion. Complex Unicode case folding and
canonical normalization can produce different results. There are up to
4,096 stored matches per tab. Character widths for joined emoji and
ambiguous-width symbols can vary by terminal.

WabAEL renders `text/html`, `application/xhtml+xml`, and `text/plain`.
It handles XHTML as HTML and treats plain text as UTF-8. Sites that depend
on scripts, dynamically loaded data, or interactive challenges may show
a limited page. HTTP and HTTPS transfers retain the 8 MiB decoded body
limit, certificate validation, and redirect limits.

## Development Status

Version `0.4.1-dev` fixes oversized bracketed paste. UTF-8 characters
may span terminal reads, and pastes are truncated at a character boundary.
The address limit remains 16 KiB. The compatibility regression was
reproduced on Debian 13 and in an Arch Linux container by forcing a
short PTY write or splitting a UTF-8 character across reads. The stock
test passed in both environments before fault injection. The fix was
verified with normal and sanitizer builds in both environments. The
original physical Arch Linux machine was outside this verification.

Phase 4 network testing reached GitHub over HTTPS. Example Domain,
evanwindproof.top, ArchWiki, kernel.org, and Wikipedia returned receive
errors in the test environment. The proxy rejected DuckDuckGo Lite
and the official HTML endpoint with CONNECT 403. Local fixtures
verified search and result navigation.

See [Architecture](docs/ARCHITECTURE.md) for the data flow and ownership rules.

## License

WabAEL is licensed under the GNU General Public License, version 3. See
[LICENSE](LICENSE) for the full text.
