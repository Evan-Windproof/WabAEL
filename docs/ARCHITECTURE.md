# WabAEL Architecture

WabAEL uses C17, libcurl for HTTP and URLs, libxml2 for HTML, and
ncursesw for the terminal interface.

```text
CLI or address editor → validated URL or provider query → HTTP(S)
                                                           ↓
Local home ─────────────────────────────────────→ rendered document
                                                           ↓
Tabs ↔ navigation/history ↔ shared cache ← document, links, anchors
                                                           ↓
                                             find and layout → terminal
```

## Modules and ownership

| Module | Responsibility and ownership |
| --- | --- |
| `main.c` | Parses options, initializes libraries, and selects interactive or dump mode. |
| `input.c` | Edits a bounded UTF-8 buffer at code-point boundaries. One editor belongs to the terminal view. |
| `search.c` | Classifies addresses, validates session provider templates, and percent-encodes explicit submissions. Provider templates borrow the runtime profile or an argv string. |
| `home.c` | Builds a local page with the same owned document representation as a network page. |
| `http.c`, `url.c` | Validate HTTP(S), handle transfers, normalize targets, and return owned responses and URLs. |
| `html.c`, `render.c`, `page.c` | Parse HTML and create immutable UTF-8 text, styles, links, and anchor offsets. Release the raw transfer body and DOM after rendering. |
| `tabs.c` | Owns tab objects, shared cache and resource counters. Each tab owns independent navigation and find state. |
| `navigation.c` | Owns tab history entries, pending URL and transfer, and the active document and layout while the tab is visible. |
| `cache.c` | Owns inactive snapshots and accounts for their allocations. Taking a snapshot transfers ownership to the caller. |
| `find.c`, `layout.c` | Borrow document text and own any match and visual row arrays. |
| `tui.c`, `theme.c` | Handle modes, keyboard events, drawing, colors, and terminal restoration. |

## Tab lifecycle and request ownership

Each tab receives a monotonically increasing ID. Display numbers are
positions in the tab strip and may change when a tab closes. Each tab
has its own history cursor, entries, logical reading position, selected
link, find query, and pending-navigation metadata. Closing a tab frees
its history, matches, and any documents unique to it. Closing the last
tab creates a new home tab.

The shared navigation store records the stable ID of the tab that owns
the single libcurl multi transfer. The terminal waits via `pselect` on
stdin, signals, transfer descriptors, and libcurl timers. Switching tabs
leaves the owner running. Completion commits to that tab. A background
result can move straight into the cache without building visual rows.
Closing the owner or cancelling its request detaches the libcurl handle
and clears the slot. Additional network commands return a busy message
while the slot is in use. There is no queue of user requests.

A navigation transaction validates and renders the candidate before changing
history. A failure preserves the earlier history entry and any available
document. Back and Forward can activate a cached snapshot. A fresh request
is used after cache eviction. Reload replaces its entry and bypasses the
cache. Fragment visits can share a snapshot, and opening a new page from
an earlier entry clears the forward branch.

## Cache and resource limits

At most 16 tabs each hold 32 history entries. History owns request and
effective URLs, HTTP status, title, and logical position, and refers to
a document by its globally unique snapshot ID. It borrows no cache
pointers. The active document has one owner. An inactive rendered
document is owned by the shared LRU, including a tab's current entry when
that tab is inactive. Closing a tab removes snapshots referenced by its
entries. Cache eviction leaves URL and reading position metadata intact.

The LRU holds at most eight documents and 16 MiB. It counts the page
object, text and array capacities, metadata, and copied strings. The
current document, visual layout, cache, and reserved find data share a
64 MiB resident budget. The cache trims to fit the remaining budget.
A single candidate document and layout may temporarily coexist during
a transactional update. The 24 MiB text, 8 MiB spans, 4 MiB link strings,
2 MiB anchor strings, 16,384 link and anchor entries each, and 16 MiB
layout bounds keep resident plus candidate document data below 128 MiB.
These are application data bounds. Process RSS also includes libraries,
ncurses, raw HTTP bodies, parsed DOMs and allocator overhead.

## Address editing, providers, and local home

The terminal keeps one editor in an explicit browsing, address, find, or
number mode, plus form, download, and authentication modes. Loading is owned by the corresponding tab. Modal editor
keys never invoke browse actions. The editor uses UTF-8 byte offsets
and terminal display columns for scrolling. In bracketed paste mode,
ncurses supplies bytes and recognizes the closing marker. The editor
holds an incomplete UTF-8 character across nonblocking reads, normalizes
line breaks to spaces in single-line fields and to LF in textareas, and discards malformed sequences and controls.
When a complete character would exceed the field limit, the editor
keeps the accepted prefix and consumes the remainder without inserting
it. The PTY tests retry short writes so the terminal receives the closing
marker even for a large paste. Navigation starts on Enter and cancellation
discards the buffer.

The classifier recognizes explicit HTTP(S) URLs, domains, IPv4 and
bracketed IPv6 literals, and localhost. An omitted scheme uses HTTPS.
Other words become a query, and `? ` forces a query. An unsupported
scheme fails locally. The provider template permits its sole placeholder
only inside a query value and validates the final HTTP(S) URL. The query
can change the query value without changing the scheme or authority.

The offline home page is generated in `home.c`. Explicit local addresses
and built-in actions use the internal router. Web link extraction and
the HTTP layer reject the internal protocol.

## Find and terminal safety

Find scans rendered UTF-8 text using a code-point prefix table and locale
lowercasing, and stores up to 4,096 nonoverlapping byte ranges per tab.
The renderer styles those ranges wherever they intersect visible glyphs.
Wrapping and resize change visual rows but do not change match offsets.
When an evicted document is fetched again, the query is rerun on the new
snapshot and the match index is restored if it still exists.

The browser keeps TLS chain and hostname validation, protocol and redirect
restrictions, and the 8 MiB decoded response cap. The HTML parser rejects
external entities and the renderer bounds DOM traversal and metadata.
Page text and URLs pass through the shared terminal control filter before
drawing. The browser never fetches embedded resources. Session save and history
persistence follow the validated profile.


## Profile, configuration, and trusted pages

A browser profile owns the validated preferences and XDG paths. CLI
provider overrides are applied after the file, then private mode
disables history and session persistence. The theme and keybinding
tables are runtime data. Keybinding dispatch applies only to browsing
commands, keeping text controls and reliable quit and escape handling
independent. Settings drafts belong to a tab. Apply updates the profile
and subsequent transfers, while Save also persists edited fields.

The internal router accepts explicit local addresses from the user or
browser navigation. A generated document carries a trusted source tag
and its local actions carry typed metadata. A normal HTML link never
receives that metadata, and Web URL resolution accepts only HTTP(S).
The TUI checks the source before dispatching local actions. Internal
pages share the renderer and Back/Forward navigation. Settings and
data views are rebuilt after reactivation instead of reusing stale
management actions.

## Storage transactions and session restore

The storage module opens directory components with `openat` and
`O_NOFOLLOW`, bounds file reads, and accepts owned regular files that
are not writable by other users. Mutations acquire a directory lock
before reading existing data. Configuration changes merge edited
fields into the file under that lock. Bookmark edits and visit appends
also read the latest snapshot under lock. Concurrent session saves
replace whole snapshots, with the last successful close winning.

Writes use an exclusive sibling temporary file, checked writes and
close, file sync, atomic rename, and a directory sync. The temporary
file is removed on failure. Deletion under the same lock addresses
one explicitly managed file. Clearing cache entries frees only
inactive snapshots, and clearing a saved session leaves live tabs
in place. For file fields and limits, see [Configuration](CONFIGURATION.md).

Persistent history stores successful external requests separately from
each tab's Back/Forward list. Session recovery creates deferred tabs
from validated entries, then activates the saved tab first. Requests
for deferred tabs start when selected and the shared transfer slot is
free. Persisted documents never include page text, cookies, search
editor contents, or caches. Only an explicit normal quit saves a
session when enabled.


## Form, session cookie, and transfer ownership

The rendered page owns a bounded form model. Text spans carry a typed
control identifier for focus and styling. Edited values stay in the form
model and password text stays out of searchable spans. Each tab may keep
its current inactive form document under an 8 MiB shared allowance
outside the history cache. The DOM and its node references are released
after rendering. Limits include 128 forms, 512 controls per document,
128 options per select, 16 KiB per field and 128 KiB of encoded data.
A confirmed submission gives the HTTP request its own copy of the body.
Credentials and edited buffers are cleared on release. History stores no
body and cannot replay form or Basic Authentication transactions.

A process-local libcurl share handle owns the cookie engine, with a
512-cookie and 256 KiB serialized budget checked at each completed hop.
Cookies require a public-suffix-aware libcurl build. Changing or clearing
the jar invalidates inactive cached responses. Navigation resolves
redirects one hop at a time and turns cookies off for the remainder of
a cross-origin redirect chain.

The shared navigation store also owns the download manager. Navigation
and download transfers contend for the same single slot, while explicit
local actions remain available. A download uses the HTTP write callback
to stream to a descriptor. It publishes the file with an atomic
no-replacement link after a successful transfer, sync and close. The
in-memory list retains up to 24 task records. Internal response information
uses an allowlist of response metadata and is generated without network I/O.

## Resource accounting

Navigation allocates response information when first requested in a tab
and frees it at teardown. Local pages borrow this snapshot. Entering a
local route drops any pending web offer. The candidate layout and page
are checked together against the 64 MiB resident budget after reservations.
Form storage accounts for vector capacity and reserves future editable
values by type. An incomplete model disables submission. The budget excludes
transient parser allocations, allocator overhead and library internals.
See [Security](SECURITY.md) for individual limits.
