# WabAEL Architecture

WabAEL is a single-view C17 browser. libcurl handles transfers and URLs,
libxml2 parses HTML, and ncursesw draws the interactive view.

```text
CLI → HTTP(S) transfer → response → semantic rendering
                                   ├─ stdout in dump mode
                                   └─ document, links, and anchors
                                        ↓
                                      navigation ↔ session history and cache
                                        ↓
                                     Unicode layout → ncursesw
```

## Modules and ownership

| Module | Responsibility and ownership |
| --- | --- |
| `main.c` | Validates CLI input, chooses dump or interactive mode, and initializes the libraries. |
| `url.c` | Resolves HTTP(S) URLs and compares document URLs with fragments removed. Callers free normalized URLs with `free`. |
| `http.c` | Owns the easy handle, optional multi handle, decoded body, and response metadata until completion. Successful consumers take ownership of the response. |
| `html.c` | Owns a temporary parser and returns the DOM and any resolved base URL. |
| `render.c` | Streams dump output or creates an immutable UTF-8 document with style spans, links, and anchor offsets. The document owns its text and copied metadata. |
| `page.c` | Selects the renderer by media type. The page owns the rendered document, effective URL, and HTTP metadata. Frees the DOM before returning. |
| `navigation.c` | Owns the active page, history, inactive-document cache, pending request, and current layout. |
| `cache.c` | Owns inactive page snapshots. Taking an entry transfers ownership to the caller. |
| `layout.c` | Computes visual rows and scroll bounds from a borrowed document. A layout owns its byte-offset row array. |
| `tui.c` | Owns the ncurses session, keyboard state, and viewport geometry. |
| `theme.c`, `utils.c` | Provide terminal colors, fallback attributes, UTF-8 decoding, and control-character filtering. |

## Document model and layout

Rendered spans carry style flags and a page-local link ID where applicable.
Each link record owns a resolved HTTP(S) URL and the byte offset of its first
visible text. The same ID styles the link text, marker, and footer entry.
When a link wraps, each visual row still refers to spans from the same
document. Bracketed numbers in ordinary text carry no link ID.

Anchor records store HTML element IDs or legacy anchor names with logical
byte offsets. Same-document navigation resolves the fragment locally and
builds a new history entry pointing at the same snapshot. An unknown
same-document anchor leaves the view and history intact.

Layout uses `wcwidth` to measure character cells and groups common combining
marks with their base character. It prefers word and CJK character boundaries
and allows long unbroken text to wrap at glyph boundaries. Width changes
recompute visual rows from the same text. The reading position is a logical
byte offset, so it can be mapped back into the new rows without downloading
or parsing the document again.

## Navigation, history, and cache

A navigation transaction keeps the current page active while a target loads.
It commits only after the response passes the HTTP and media-type checks and
the document, layout, and history metadata are ready. Network errors, failed
rendering, and cancellation release the candidate and preserve the current
entry. Reload bypasses the cache and replaces the current history entry.
A successful new navigation after Back truncates the forward branch.

The 32 history entries hold request and final URLs, title, HTTP status,
snapshot ID, and logical reading state. They never borrow pointers from
the cache. The active page has one owner. When it becomes inactive, it can
move into the cache if a history entry still references its snapshot ID.
The cache retains up to eight inactive snapshots within 16 MiB and evicts
the least recently active document first. Its accounting includes allocation
capacities, links, anchor records and strings, URLs, and the page object.
The current page and visual-row array are outside that budget. A cache miss
refetches the recorded request URL and clamps the saved position to the
available text.

## Requests and terminal events

Dump mode performs one synchronous transfer using the same HTTP policy as the
interactive mode. The terminal starts one libcurl multi transfer at a time.
The event loop uses `pselect` to wait for terminal input, signals, libcurl
descriptors, or the next transfer timer. It redraws when visible state
changes. Esc, quit, and handled termination signals detach and free the
active transfer, and quit restores the cursor and terminal modes.

libcurl restricts the initial request and redirects to HTTP and HTTPS,
validates certificates and hostnames, limits redirects to ten, and caps
decoded bodies at 8 MiB. The connection and full request timeouts are ten
and thirty seconds respectively. The HTML parser rejects external entities
and limits renderer traversal depth. Interactive text, span, link, anchor,
and row buffers all have explicit allocation limits.

Page text and URLs pass through the shared terminal filter before ncurses
draws them. No page triggers downloads of embedded content. History, cache,
and request state are released on exit.
