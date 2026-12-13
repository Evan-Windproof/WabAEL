# Phase 7 measurements

The Phase 6 release at 697e424fd9c19c901f1f5c2de1719979cc525dc8 and the
0.7.0-dev release build were run sequentially with the same benchmark
driver. The Phase 6 stage probe linked the baseline objects and headers.
Reproduce the current build with `make benchmark`. The Python driver also
accepts a browser path and an optional matching stage probe path. It emits
medians, nearest-rank P90 and raw JSON samples.

Debian 13.7 x86-64, AMD EPYC 9V45, two CPUs of quota, GCC 14.2, C17 -O2,
default Makefile flags of each revision. Libraries were libcurl 8.14.1
(OpenSSL 3.5.7 and libpsl 0.21.2), libxml2 2.9.14 and ncursesw 6.5.
Arch compatibility used GCC 16.2.1, libcurl 8.23.0, OpenSSL 4.1.1,
libpsl 0.21.5, libxml2 2.15.4 and ncurses 6.6.

## Results

One warm-up and 15 timed samples per series. Columns give median / P90.
Times are milliseconds. No system caches were flushed.

| Metric | Phase 6 | Phase 7 | Median change |
|---|---:|---:|---:|
| Start to visible home | 14.643 / 16.074 | 13.603 / 18.285 | -1.040 |
| Home RSS, KiB | 7304 / 7304 | 7288 / 7288 | -16 |
| One page RSS, KiB | 8040 / 8040 | 8028 / 8028 | -12 |
| Five tabs RSS, KiB | 8184 / 8184 | 8032 / 8032 | -152 |
| Ten tabs RSS, KiB | 8432 / 8432 | 8116 / 8116 | -316 |
| Sixteen tabs RSS, KiB | 8712 / 8712 | 8192 / 8192 | -520 |
| Idle CPU ticks in 0.5 s | 0 / 0 | 0 / 0 | 0 |
| Large loopback dump | 33.638 / 68.001 | 33.967 / 67.364 | +0.329 |
| HTML parse | 2.005 / 3.993 | 2.786 / 3.881 | +0.781 |
| Render document | 2.497 / 3.430 | 3.356 / 5.045 | +0.859 |
| Reflow at 80 columns | 0.767 / 0.898 | 0.749 / 1.098 | -0.018 |
| Cached Back | 0.510 / 4.328 | 0.433 / 1.706 | -0.077 |
| Switch to first tab | 0.745 / 2.861 | 0.449 / 0.606 | -0.296 |
| Find one word | 0.845 / 4.071 | 0.689 / 2.055 | -0.156 |
| Profile init including INI | 0.138 / 0.311 | 0.078 / 0.092 | -0.060 |
| Load bookmarks and history | 0.319 / 0.402 | 0.277 / 0.378 | -0.042 |
| Loopback download, MiB/s | 211.561 / 361.007 | 258.796 / 586.604 | +47.235 |
| Release bytes, single build | 192096 | 203496 | +11400 |

Each startup uses a fresh process, empty temporary profile and a 100 by 19
PTY. RSS uses Linux VmRSS with one ordinary loopback page and additional
offline home tabs. Idle ticks use procfs user plus system CPU at 100 Hz.
Zero means below sampling resolution. Response details are now allocated
only on demand, avoiding a large fixed snapshot for each unused tab.

The 155,032-byte fixture has 5,000 Unicode paragraphs. Dump includes startup,
HTTP, parsing and output to /dev/null. Separate in-process measurements
use CLOCK_MONOTONIC with the same bytes, config with history enabled and
100 synthetic records per file. Interactive times include PTY decoding.
The first page is requested once across Back and tab switching. Throughput
covers confirmation to completion of an 8 MiB transfer including local
storage. Separate 32 MiB streaming regressions sampled RSS at roughly 40 ms
intervals and observed 8024 to 8076 KiB on Phase 6 and 8008 to 8060 KiB on
Phase 7. Brief peaks may be missed.

Shared CPU scheduling and filesystem caching affect latency and throughput.
The parse and render medians increased in this run. Traversal checks add
work, but this experiment does not isolate their cost. The larger executable
includes release hardening and additional checks. Cold-cache startup, WAN
throughput and physical hardware comparison were not measured.
