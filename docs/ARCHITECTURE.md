# WabAEL Architecture

WabAEL processes one request per invocation. The C17 executable uses
libcurl for transfer and URL handling, and libxml2 for HTML parsing.

```text
CLI argument → URL validation → HTTP(S) GET → response metadata and body
                                             ├─ HTML → DOM → text renderer
                                             └─ plain text → terminal filter
```

## Module responsibilities and ownership

| Module | Responsibility | Ownership |
| --- | --- | --- |
| `main.c` | Parse CLI options, initialize and clean up libraries, select output based on the response media type, and set the exit status. | Owns the normalized URL, response, and parsed document for the duration of the request. Standard output and error are borrowed. |
| `url.c` | Default bare CLI inputs to HTTPS, validate allowed protocols, and resolve document bases and link targets through the libcurl URL API. | Disposes of temporary URL handles and buffers. The caller frees successful URL strings with `curl_free`. |
| `http.c` | Configure one libcurl easy handle, enforce the request policy, grow the response buffer, and copy response metadata. | Owns the easy handle until transfer completion. On success it transfers the body and metadata to the caller, who releases them through `http_response_free`. |
| `html.c` | Parse HTML with recovery, choose an encoding, prevent entity loading, and inspect the head for the first usable base URL. | Borrows the body, content type, and final URL for parsing. Owns the temporary parser and transfers the DOM and optional base URL to the caller through `html_document`. |
| `render.c` | Traverse the DOM, apply formatting rules, and emit numbered links. | Borrows the DOM, base URL, and output stream. Owns an array of references to link nodes and frees the array before returning. The DOM outlives rendering. |
| `utils.c` | Compare ASCII protocol tokens, validate UTF-8, and filter terminal controls from displayed text. | Operates on borrowed byte spans and has no persistent state. |

## Request and rendering boundaries

libcurl limits protocols on both the initial request and redirects. TLS chain
and hostname checks use libcurl's TLS backend and the system trust store.
The write callback enforces the size limit on decoded bytes even for
compressed responses and responses without a length header. WabAEL makes a
single navigation and follows HTTP redirects. Links, images, styles, scripts,
and other resources found while parsing do not initiate transfers.

The HTML parser runs with network access disabled, and its external entity
loader rejects both local and remote sources during parsing. Only a single
HTML parse runs at a time, and the code restores the previous loader once
parsing completes. Recursive renderer walks have a 128-level limit. Ordinary
text collapses ASCII whitespace and preserves nonbreaking spaces. Preformatted
content preserves spacing as supplied by the DOM, with line endings
normalized for terminal output. The formatter and plain text output share
a UTF-8-aware filter for control characters, CSI, OSC, and other common
escape sequences.

Link numbers follow DOM order. The renderer retains pointers to the source
nodes and resolves URLs again for the footer, so repeated links sharing a
long base URL do not each retain a second copy of the resolved string in
memory.
