# WabAEL

**Version: 1.0.1**

**WabAEL — The Web, in its purest form.**

WabAEL is an independent, lightweight, text-only terminal browser for Linux.
It formats HTTP and HTTPS pages as readable text. “Wab” comes from Web,
and “AEL” comes from the first three letters of Aelthoren.

## Built-in Homepage

Run `wabael` in an interactive terminal to open the configured home page
or restore a saved session when enabled. The default is the locally
generated `wabael://home`. Press Enter or Ctrl+L to start typing. Alt+Home
or `H` opens the configured homepage, while `I` opens the offline page.
New tabs start offline.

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

## Forms, downloads and response information

Tab and Shift+Tab focus links and form controls. Enter opens a field or
activates a button. Space toggles a focused checkbox or radio button.
WabAEL supports explicit GET and URL-encoded POST submissions and masks
password input. Press `U` to respond to a Basic Authentication challenge
over verified HTTPS. See [Forms](docs/FORMS.md).

Press `W` to save a link or an offered attachment, `M` to open
`wabael://downloads`, and `i` to inspect a loaded page. Page information
shows response metadata locally and omits query strings and fragments.
Downloads use a streaming transfer and remain on disk in private mode.
See [Downloads](docs/DOWNLOADS.md).

Cookies are enabled by default for the current process. Set
`[privacy] cookies = disabled` or use `--no-cookies` to disable them.
Clear session cookies from `wabael://data` using `D`.
See [Privacy](docs/PRIVACY.md).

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

## Settings, Bookmarks, and History

Use `S` for Settings, Ctrl+D to bookmark a web page, `B` for bookmarks,
`Y` for persistent history, `D` for browsing data, and `A` for About.
These pages are local and can also be opened with a `wabael://` URL
from the address bar or command line. Filter and edit records through
their numbered actions, and confirm deletions with `y`.

The INI supports a custom homepage, search provider, theme, and resource
limits. Settings can apply a draft for this run or save it. Use
`--config FILE` to load an alternative configuration, or
`--no-config` to use defaults. The flags are mutually exclusive.
[Configuration and default values](docs/CONFIGURATION.md) · [Keybindings](docs/KEYBINDINGS.md)

Persistent history is separate from each tab's in-memory Back/Forward
history. Session saving stores tab URLs, order, and the active tab only.
When restore is enabled, WabAEL loads the active tab first and loads the
others on demand. Explicit startup destinations take priority. Page
documents stay in the in-memory cache.

## Privacy

An explicit DuckDuckGo search sends the submitted keywords to DuckDuckGo.
A custom provider receives the queries sent to it. Third-party services
can see the requests they receive. Address editing sends no suggestions,
and failed URL visits produce an error without generating a search.
WabAEL collects no telemetry. Persistent history and session save/restore
are off by default. Explicit bookmarks and enabled persistence use local
plaintext files. History and session URLs can contain search terms or
other sensitive query parameters.

`--private` blocks browsing-data and configuration writes, and disables
session restoration. It reduces local persistence. Websites, network
operators, and search providers still receive ordinary network requests.
[Privacy and file handling](docs/PRIVACY.md)

## Installation

### Install from Source

```bash
git clone https://github.com/Evan-Windproof/WabAEL.git
cd WabAEL
make
sudo make install
```

### User-local Installation

```bash
make PREFIX="$HOME/.local" install
```

Ensure `$HOME/.local/bin` is included in your PATH.

### Usage

```bash
wabael
wabael https://example.com
wabael --help
man wabael
```

### Uninstallation

```bash
sudo make uninstall
```

For a user-local installation:

```bash
make PREFIX="$HOME/.local" uninstall
```

Uninstallation does not remove personal configuration
or browsing data.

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

WabAEL 1.0.0 marks the first public release of the project.

The initial development roadmap is complete. WabAEL is
transitioning to regular version-based maintenance.

Future updates will focus on reliability, bug fixes,
security improvements, performance, and website compatibility.

Independent third-party security auditing and coverage-guided
fuzz testing have not yet been completed.

There is no fixed release schedule.

See [CHANGELOG.md](CHANGELOG.md) for version history
and [ROADMAP.md](ROADMAP.md) for future maintenance plans.

## License

WabAEL is licensed under the GNU General Public License, version 3. See
[LICENSE](LICENSE) for the full text.

## Name Origin

Wab comes from Web, while AEL comes from the first
three letters of Aelthoren.

**WabAEL — The Web, in its purest form.**
