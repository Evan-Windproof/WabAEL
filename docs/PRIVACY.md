# Privacy

WabAEL does not collect telemetry, download embedded page resources,
persist cookies, or sync browser data. Bookmarks are saved explicitly.
Persistent browsing history and session save/restore are off by default.
Dump mode does not create history or session data.

`--private` applies to the entire process. It permits reading preferences
and bookmarks, disables persistent history and session save/restore, and
blocks configuration, bookmark, and browsing-data writes. The process can
still create in-memory history and cache entries, which are freed at exit.
Private mode reduces WabAEL's local data. Websites, network operators, and
search providers can still receive normal network requests.

An explicit search sends its keywords to the configured provider.
Editing an address sends no remote suggestions. A failed URL navigation
does not trigger a search. History and session URLs may include query
parameters or search terms even though there is no separate query log.

Cookie state lives in memory and is shared by tabs in one process.
Private launches have their own cookie container. The cookie engine
requires libcurl with public-suffix support. It uses libcurl domain,
path, Secure, and expiry handling, including libcurl's local-loopback
Secure-cookie exception. It provides no browser-style SameSite policy,
third-party isolation, or cookie partitioning. Cross-origin redirects
stop using the cookie jar for the rest of the chain. Disable cookie
reception and sending with `--no-cookies`, or clear cookies in
`wabael://data` to end the browser's current login session.

Form edit buffers and Basic credentials remain in process memory.
WabAEL clears sensitive buffers it owns when possible. TLS verification
is required, and Basic credentials are sent only to the confirmed HTTPS
resource. A remote response can still contain data the website chooses
to reflect. Explicit downloads are a disk-write exception in private
mode. The files remain after exit and there is no persistent download
task history.

Local files store plaintext. WabAEL creates directories with mode 0700
and files with mode 0600, rejects symlinks and unsafe file types, and
opens a directory-level lock before a write transaction. Existing files
must be owned by the current user, regular, and free of group or other
write permissions. Data management deletes only the named managed files
after confirmation. History, bookmarks, saved sessions, and the in-memory
cache are independently managed.

Cross-origin form submissions omit the shared cookie jar. Page information
uses a generic title for responses marked for no replay. A completed task
or a task ineligible for retry releases its URL at transfer end. URLs can
still contain sensitive text in their paths. Avoid passing secrets on the
command line, where process listings or shell history can expose them.
