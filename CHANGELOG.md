# Changelog

All notable changes to WabAEL are documented in this file.

## [1.0.1] - Linux Compatibility Update

### Fixed

- Fixed fragment-only URL resolution with older libcurl versions.
- Improved connection-error test portability.
- Restored Shift_JIS HTML decoding on minimal Fedora and openSUSE environments by documenting and installing the required character conversion modules.

### Compatibility

Successfully built and tested on:

- Arch Linux
- Debian 13
- Ubuntu 24.04 LTS
- Fedora 43
- openSUSE Tumbleweed

No additional linked libraries or major features were introduced.

## [1.0.0]

### First Public Release

- Finalized the first stable version number.
- Added a Linux manual page.
- Improved installation and uninstallation support.
- Prepared release documentation and distribution packages.
- Consolidated features developed during Phases 1–7.

## [0.7.0-dev] - Hardening

- Improved memory safety and resource management.
- Strengthened URL and HTTP handling.
- Improved terminal input filtering.
- Added static and dynamic analysis.
- Added randomized testing and stress testing.
- Added performance benchmarks.
- Established Debian and Arch Linux CI.

## [0.6.0-dev] - Web Interaction

- Native HTML forms.
- GET and POST submissions.
- In-memory cookies.
- HTTP Basic Authentication.
- Streaming file downloads.
- Download manager.
- Page information.

## [0.5.0-dev] - Personalization

- INI configuration.
- Custom themes and keybindings.
- Bookmarks.
- Optional browsing history.
- Private browsing mode.
- Optional session restoration.
- Internal browser pages.

## [0.4.1-dev]

- Improved UTF-8 paste handling.
- Fixed oversized input handling.
- Improved terminal regression tests.

## [0.4.0-dev] - Browsing

- Interactive address bar.
- Tabbed browsing.
- In-page text search.
- DuckDuckGo Lite integration.
- Custom search providers.
- Internal home page.

## [0.3.0-dev] - Navigation

- Keyboard-driven link navigation.
- Back and forward navigation.
- Page reloading.
- Navigation history.
- Page caching.
- Request cancellation.

## [0.2.0-dev] - Terminal Interface

- ncursesw terminal interface.
- Unicode text rendering.
- Text wrapping.
- Terminal resizing.
- Link highlighting.
- Non-interactive dump mode.

## [0.1.0-dev] - Core Engine

- Initial HTTP and HTTPS support.
- HTML parsing and text extraction.
- Hyperlink extraction.
- TLS certificate verification.
- Basic command-line interface.
