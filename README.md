# WabAEL

**WabAEL — The Web, in its purest form.**

## Project Overview

WabAEL is an independent, lightweight, terminal-based web browser for Linux.
It fetches one page at a time and prints readable text to the terminal.
“Wab” comes from Web, and “AEL” comes from the first three letters of Aelthoren.

## Design Philosophy

WabAEL is Linux-first, text-only, and keyboard-first. It uses small,
separate C modules for fetching, parsing, and rendering. The client collects
no telemetry, stores no browsing data, and makes no automatic subresource
requests. Access to the requested site still uses ordinary HTTP or HTTPS.

## Features

- Fetches HTTP and HTTPS pages with certificate and hostname verification,
  up to ten redirects, automatic decompression, a ten-second connection
  timeout, and a thirty-second total request timeout.
- Renders HTML titles, headings, paragraphs, lists, quotations, code, and
  tables. It retains image alt text and prints numbered HTTP and HTTPS links.
- Resolves links using the final response URL and the first usable HTTP(S)
  base element in the document head.
- Prints plain text and filters terminal control characters and escape
  sequences. Response bodies are limited to 8 MiB after decompression.

## Dependencies

- Runtime and development libraries: libcurl 7.62 or later and libxml2 2.9 or
  later, plus a system CA certificate store for HTTPS.
- Build tools: a C17 compiler, GNU Make, and pkg-config.
- Offline tests: Python 3 and the OpenSSL command-line tool. The browser
  executable runs independently of these test tools.

On Arch Linux:

```sh
sudo pacman -S base-devel pkgconf curl libxml2 ca-certificates python openssl
```

On Debian or Ubuntu:

```sh
sudo apt install build-essential pkg-config libcurl4-openssl-dev libxml2-dev ca-certificates python3 openssl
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
Use `make clean` to remove both build directories.

`CC`, `CFLAGS`, `CPPFLAGS`, and `LDFLAGS` can be set on the Make command
line. Use `make install` to install to `/usr/local/bin` or use
`make PREFIX="$HOME/.local" install` for a user-local installation. Both
`install` and `uninstall` accept `PREFIX` and `DESTDIR`.

## Usage

```sh
./build/wabael https://example.com
./build/wabael example.com
./build/wabael --help
./build/wabael --version
```

Use `wabael` directly after installing it. An omitted scheme defaults to
HTTPS. Page text goes to stdout, diagnostics go to stderr, and a failed
request or unsupported response returns a nonzero status.

## Current Limitations

This release renders documents labeled `text/html`, `application/xhtml+xml`,
or `text/plain`. XHTML is processed as HTML. Plain text is treated as UTF-8,
with malformed bytes replaced or filtered. HTML encoding support depends on
the declared charset and libxml2. Table output uses simple column separators
and covers basic rows and cells. Extremely deep DOM content is omitted.

WabAEL provides one-shot CLI browsing with a numbered link list. Interactive
navigation, forms, page history, scripting, CSS rendering, and graphical media
are outside this release.

## Development Status

WabAEL is at Phase 1, version `0.1.0-dev`. The Phase 1 build and loopback
tests were verified on Debian 13 with GCC 14.2, libcurl 8.14.1, and libxml2
2.9.14. The test suite also passed with AddressSanitizer,
UndefinedBehaviorSanitizer, and leak detection enabled. An HTTPS fetch from
GitHub succeeded. Requests to Example Domain, kernel.org, the ArchWiki, and
Wikipedia failed with a receive error in the restricted development
environment. Arch Linux remains the primary target.

See [Architecture](docs/ARCHITECTURE.md) for the module boundaries and
ownership rules.

## License

WabAEL is licensed under the GNU General Public License, version 3. See
[LICENSE](LICENSE) for the full text.
