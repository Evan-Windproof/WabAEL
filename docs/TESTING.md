# Testing WabAEL

Run from the repository root on Linux with the [build packages](../README.md),
UTF-8 locale data, xterm terminfo, Python 3.10 or newer, OpenSSL CLI,
a working PTY, loopback sockets and procfs. Tests use temporary profiles
and synthetic credentials. Run as an unprivileged user. Do not point the
fixtures at a real profile. Clean before changing compiler in one build tree.

| Command | Purpose |
|---|---|
| `make test` | Three C programs, CLI, PTY, profile and HTTP/HTTPS suites |
| `make CC=clang BUILD_DIR=build/clang test` | Separate Clang build |
| `make analyze` | GCC analyzer with format, shadow and conversion warnings. Inspect stderr even on success |
| `make sanitize` | Debug test suite under ASan and UBSan with leak detection and halt on error |
| `make fuzz-smoke` | Two-second sample of generated workflows |
| `make fuzz FUZZ_SECONDS=60` | Seeded functional fuzzing with the debug binary |
| `make stress-test` | Long-lived private PTY and local servers |
| `make benchmark` | [Benchmark protocol](BENCHMARKS.md) |
| `make DESTDIR="$stage" install` and `make DESTDIR="$stage" uninstall` | Set stage to a fresh temporary directory first. Check the staged version and subsequent removal |

Use `readelf -hW -lW -dW -Ws build/wabael` to inspect ELF type, GNU_STACK,
GNU_RELRO, NOW flags, stack checking and fortified calls. For optional
Memcheck run `valgrind --leak-check=full --error-exitcode=1 build/test_browsing`
and repeat for test_layout and test_cache with matching libc debug symbols.

## Linux compatibility matrix

The [Linux Compatibility workflow](../.github/workflows/compatibility.yml)
builds WabAEL, runs the full test suite, checks the binary's version and
dynamic libraries, and exercises staged installation and uninstallation on
Arch Linux, Debian 13, Ubuntu 24.04 LTS, Fedora 43, and openSUSE Tumbleweed.
The [Browser checks workflow](../.github/workflows/checks.yml) separately
tests GCC and Clang on Debian and Arch and runs GCC analysis and sanitizer
checks.

The legacy HTML tests check that both an HTTP charset and an HTML meta
charset decode Shift_JIS to the same UTF-8 text. Fedora 43 and openSUSE
Tumbleweed ship libxml2 builds that use glibc's iconv for this conversion.
Their minimal container images omit the Shift_JIS converter. Install
`glibc-gconv-extra` on Fedora or `glibc-gconv-modules-extra` on openSUSE
for legacy encodings on those systems. The compatibility workflow installs
these packages only on the two affected distributions. WabAEL uses the
system libxml2 and adds no linked libraries for this support.

## Local evidence for 0.7.0-dev

The baseline passed three C programs and 18 CLI, 21 PTY, nine profile
and 11 web tests. The new suite retains those groups with 13 web tests.
Debian 13 GCC 14 and Clang 19 passed release tests. Debian GCC and an
offline Arch base-devel container with GCC 16 passed release tests, staged
installation, uninstallation and ASan/UBSan with leak detection. Arch ran
before a final PTY helper change to consume output after process exit.
The GCC 14 analyzer reported no remaining diagnostics. Valgrind 3.24
reported zero errors across the three C programs using a temporary matching
Debian libc loader and symbols. Dynamic tools cover executed paths only.

The generator uses Python random seed 707. Each iteration constructs
valid HTML from four tags, a form and an HTTP route, pastes Unicode text,
checks URL encoding against urllib and verifies a suggested name from
either disposition syntax. It cancels the save and checks the temporary
private profile. Debian Python 3.12.14 completed 591 workflows in 60.084 s
with no crash or timeout. Arch Python 3.14.10 completed 24 in 2.036 s.
The time budget is shared across stages. No branch coverage was collected.
This functional generator has no independent per-parser mutation campaigns,
coverage feedback or dedicated INI, TSV and local action generators.

The private stress run completed 1,000 tab cycles, 1,000 About/Back cycles,
500 resizes, 200 request cancellations and 100 download cancellations.
Ten block samples showed three open descriptors throughout and RSS from
7,900 to 7,940 KiB. No download remnants or unexpected profile writes
were observed. This finite test cannot establish a long-term upper bound.

Three extra passes covered oversized paste, monochrome display and
cancellation. Separate PTY launch, exit and termios checks used xterm,
xterm-256color, vt100, linux and dumb. These TERM settings do not reproduce
physical consoles, multiplexers or SSH. See [Audit](AUDIT.md) for two
test timing issues encountered under load.

Public network checks are separate from CI. A GitHub HTTPS dump succeeded.
Example.com, ArchWiki, kernel.org, evanwindproof.top and a DuckDuckGo Lite
query ended with receive errors. These paths remain unverified. No TLS
checks were disabled. The CI definition targets Debian and Arch with
GCC and Clang. Local success is not evidence of a hosted run.

The [first hosted run](https://github.com/Evan-Windproof/WabAEL/actions/runs/49147702419)
passed all four compiler and distribution combinations at 8d37df0,
including the final PTY helper. GCC jobs included the analyzer, sanitizer
suite and short generator check. GitHub reported a Node 20 deprecation
warning for checkout. The workflow now pins checkout v7.0.1 for Node 24.
