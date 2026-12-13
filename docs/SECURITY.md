# Browser security controls

Review the [trust boundaries](THREAT_MODEL.md) before using WabAEL with
sensitive data. This development build has no independent certification.

## Transport and user decisions

HTTP is plaintext. HTTPS uses libcurl's certificate chain and hostname
verification with the system trust store. Only HTTP and HTTPS are available
for network navigation. Each redirect is checked. HTTPS redirects to HTTP
are refused. URL user information is stripped from web links and command
line navigation and rejected in provider and home settings. These checks
do not restrict access to local networks or provide phishing protection.

The header budget is 64 KiB. Content type and disposition must fit their
individual buffers. Decoded page data and discarded non-success data have
separate 8 MiB limits. The latter accumulates across redirects. Downloads
stream to disk with a separate configured limit.

[Forms](FORMS.md) require confirmation. A direct action can target another
origin or plaintext HTTP. Check the origin and transport before consenting.
Password controls require HTTPS POST. Basic authentication requires HTTPS.
Narrow prompts can require resizing to verify the origin. Sensitive requests
cannot follow cross-origin redirects. Cross-origin submissions omit cookies.
Cookies use libcurl with public suffix support and live in memory. Read
[Privacy](PRIVACY.md) for scope, policy gaps and persistence exceptions.
Masking and best-effort clearing do not remove copies held by third-party
libraries or prevent a site from reflecting a secret.

## Documents and display

libxml2 builds a DOM with external resource loading restricted. Document
checks allow up to 200,000 nodes and depth 128 after parsing. This limits
downstream traversal and leaves transient parser memory outside the cap.
Form limits include 128 forms, 512 controls, 128 options per select, a
2 MiB model data budget and a 128 KiB pair budget. See [Architecture](ARCHITECTURE.md)
for resident memory accounting. These are application budgets, not OS quotas.

WabAEL treats web content as text. It filters terminal and bidirectional
formatting controls and uses wide-character display functions. Width and
glyph similarity can still mislead readers. Only locally constructed pages
can supply typed browser actions. Web labels cannot grant local authority.

## Local integrity and build

Profile transactions use checked paths, ownership checks, locks and atomic
replacement. The files are plaintext. [Downloads](DOWNLOADS.md) require a
chosen destination and use exclusive temporary files and no-replace
publication. Directory synchronization after publication is best effort.
A forced process kill can leave a temporary file. Private browsing permits
explicit downloads.

Linux release builds request PIE, strong stack protection, level 2
fortification, full RELRO and a non-executable stack. Toolchain overrides
can change these properties. Debug sanitizer builds use separate flags.
Keep libcurl, its TLS and public suffix backends, libxml2, ncursesw and
the system CA bundle current through the distribution. Tested versions
do not establish the oldest supported combination or a clean CVE status.
