# WabAEL Architecture

WabAEL processes one page per invocation. The C17 executable uses libcurl
for transfer and URL handling, libxml2 for HTML parsing, and ncursesw for
interactive terminal output.

```text
CLI → URL validation → HTTP(S) GET → sanitized text or HTML DOM
                                         ↓
                                  semantic rendering
                                    ├─ stdout in dump mode
                                    └─ text and style spans → layout → ncursesw
```

## Modules and ownership

| Module | Responsibility and ownership |
| --- | --- |
| `main.c` | Chooses the output mode, handles the CLI and diagnostics, and owns the response and any rendered page. The HTML tree and response body are released before the event loop. |
| `url.c` | Validates HTTP(S) addresses and resolves bases and links. Successful URL strings belong to the caller and are freed with `curl_free`. |
| `http.c` | Owns the transfer handle while fetching. Transfers the body, final URL, media type, HTTP code, and effective protocol to the caller on success. |
| `html.c` | Parses with recovery and prevents external entity access. Owns the temporary parser and returns a DOM and optional base URL. |
| `render.c` | Walks the DOM and either streams text to stdout or builds a UTF-8 text buffer with sorted, nonoverlapping style spans. Borrows link nodes while rendering and frees the link array before returning. |
| `layout.c` | Borrows the rendered document, caches byte-offset ranges for visual rows, and computes scroll limits and logical anchors. It has no ncurses dependency. |
| `tui.c` | Borrows the rendered document and response metadata. Owns the ncurses session and visual layout and frees them on exit. |
| `theme.c` | Assigns colors and attributes, using the default background or monochrome attributes according to terminal capabilities. |
| `utils.c` | Provides UTF-8 decoding and filtering for terminal-facing text. |

## Rendering and safety

libcurl restricts initial and redirected requests to HTTP and HTTPS and
validates certificates and hostnames. The write callback caps decoded
response bodies at 8 MiB. Hyperlinks and other subresources never trigger
additional requests. The HTML parser disables networking, rejects external
entities, and bounds DOM rendering depth.

The renderer emits semantic spacing for headings, lists, paragraphs, and
container elements. Adjacent standalone links with a date or block structure
inside a block container receive entry boundaries. Plain inline anchors retain
their surrounding prose. Link metadata comes from anchors with resolvable
HTTP(S) targets. The saved style ranges mark link text, numbers, and URLs
even when the terminal wraps those ranges across multiple rows. Literal
bracketed numbers in the source text receive ordinary text style.

A shared control filter strips unsafe C0/C1 characters and ANSI escape
sequences from output. The full-screen interface uses wide-character
ncurses APIs for drawing. URL display also runs through the control filter,
and terminal mode changes originate from ncurses. The interactive buffers
cap text at 24 MiB, spans at 8 MiB, and the cached visual rows at 16 MiB.
Dump mode streams the text without creating these buffers.

## Layout and event loop

Layout decodes UTF-8 and uses `wcwidth` in the active character locale to
compute cell widths. A spacing character and common combining marks share
a drawing cluster. Tabs expand to eight-column stops. Visual row ranges
favor word boundaries and CJK character boundaries, and long tokens can
break at a glyph boundary. Code spans preserve indentation and spaces.
Reflow updates only byte ranges into the immutable document.

The event loop waits for keyboard input or signals with `pselect`. It
redraws after a scroll or resize and otherwise stays idle. The first
visible row's document offset anchors the view. A resize reflows when the
width changes, maps the anchor to its new row, and clamps the view to the
last usable top row. Small terminal sizes preserve the anchor until the
content region can be displayed again. Neither scrolling nor resizing
fetches or reparses the page.

Quit keys and handled interrupt, termination, and hangup signals release
the layout, restore the original cursor and terminal modes, and close the
ncurses session.
