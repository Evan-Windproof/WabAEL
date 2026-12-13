# Configuration and local data

WabAEL uses the standard XDG directories and creates application directories
when an operation first needs to write a file.

| File | Location with default XDG settings |
| --- | --- |
| Configuration | `~/.config/wabael/config.ini` |
| Keybindings | `~/.config/wabael/keybindings.ini` |
| Bookmarks | `~/.local/share/wabael/bookmarks.tsv` |
| Browsing history | `~/.local/state/wabael/history.tsv` |
| Saved session | `~/.local/state/wabael/session.tsv` |

Absolute `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, and `XDG_STATE_HOME` replace
the corresponding base directories. Unset or invalid values fall back to
the paths above relative to an absolute `HOME`. WabAEL keeps functioning
with in-memory defaults if a storage path is unavailable. An explicit
`--config FILE` selects a different INI file and does not move the data
files. It conflicts with `--no-config`, which skips the configuration and
keybinding files for this launch. Command-line overrides apply for this
run. Private mode takes precedence over persistence settings.

## Complete defaults

```ini
[browser]
homepage = wabael://home
max_tabs = 16
restore_session = false
confirm_exit = false

[search]
provider = DuckDuckGo Lite
url = https://lite.duckduckgo.com/lite/?q={query}

[privacy]
save_history = false
save_session = false
cookies = session

[history]
max_entries = 1000

[theme]
preset = default
background = default
foreground = #EEEFF1
secondary = #A0A0A0
link = #82BAFF
accent = #00B028
selection = #28563D
active_tab = default
error = #FF5555
warning = #E5C07B
match = default

[network]
connect_timeout = 10
request_timeout = 30
max_redirects = 10

[downloads]
directory = auto
max_file_size_mib = 4096
confirm_download = true
```

The INI is UTF-8, capped at 256 KiB, with named sections, one assignment
per line, and full-line `#` or `;` comments. Leading and trailing
whitespace around keys and values is ignored; a color such as `#82BAFF`
is a value. A duplicate key uses the last valid value. Invalid values
keep the previous valid value or built-in default and produce a diagnostic.
Unknown entries and comments survive ordinary edits. The file supports
literal strings only, with no expansion, commands, or includes.

An external homepage uses an absolute HTTP(S) URL. New tabs open the
offline home page. Use `I` to open the offline home page when a configured
homepage is unavailable. `max_tabs` accepts 1–16 and limits new tabs and
restoration. Lowering it keeps tabs already open. Timeouts are in seconds.
Connect timeout accepts 1–10, request timeout 1–30, and redirects 0–10.
TLS and protocol validation are mandatory.

`cookies` accepts `session` or `disabled`. `--no-cookies` takes precedence
for the current process. `directory` accepts `auto` or an absolute path.
`max_file_size_mib` accepts 1–4096. With `confirm_download = false`,
accepting the editable path is the confirmation. Private downloads
always show the additional reminder before writing a file. The request
timeout also applies to download stalls. The total download timeout
is one hour.

Use one `{query}` placeholder in an HTTP(S) query parameter value for
a search provider. `--search-url TEMPLATE` overrides the file for this
run. Provider names accept up to 127 UTF-8 bytes, and homepage and search
template values accept up to 16 KiB.

Theme presets are `default`, `dark`, `monochrome`, and
`high-contrast`. Colors accept `default`, the eight basic color names,
or `#RRGGBB`. RGB uses the terminal's indexed palette when available.
Limited terminals use standard colors or attributes. WabAEL does not
rewrite the terminal palette. Editing a theme field previews it.

## Settings and records

Open `wabael://settings` with `S` or through the offline home page.
Tab and Shift+Tab or Up and Down select a setting. Enter edits or
toggles it. Numbered actions are also available. **Apply** changes this
run, **Save** persists and applies the draft, and **Cancel** abandons
unapplied edits. Theme fields preview while staged. Session restore
settings take effect at the next launch.

Ctrl+D opens the title editor for the current external page and saves
the bookmark on Enter. An existing normalized URL updates its title
and keeps its category and creation time. The bookmarks page can edit
each field, filter by title, URL, or category, sort by title or time,
and open a result in a new tab using `T` or Shift+Enter. History shows
successful external network navigations when enabled and supports
filtering, reopening, and deletion. Use `D` for local-data management.
Destructive actions require `y`; Esc or `n` cancels. Clearing a saved
session suppresses saving it again on exit for the current run.

## TSV format

Each file starts with a kind-specific header
(`WabAEL-bookmarks\t1`, `WabAEL-history\t1`, or `WabAEL-session\t1`).
Every subsequent UTF-8 line has five tab-separated fields in this order:

```text
id    unix-time-seconds    title    url    category
```

The escapes are `\\\\`, `\\t`, `\\n`, and `\\r` for a literal
backslash, tab, newline, and carriage return respectively. Limits are
16 MiB per file, 16 KiB per URL, 255 bytes per title, and 127 bytes per
category. Bookmark files accept up to 4,096 records, while persistent
history retains up to the configured 1–1,000 newest entries. Sessions
hold at most 16 ordered entries with sequential IDs, zero times,
empty titles, and exactly one `active` category. A session stores no
scroll offset or back/forward stack.

Malformed bookmark and visit rows are skipped. A malformed session
falls back to the configured homepage. An unsupported file header
produces a read error. History strips URL credentials, and bookmarks
and sessions reject URLs with credentials. Search terms or access
tokens in query parameters can still appear in saved URLs.
