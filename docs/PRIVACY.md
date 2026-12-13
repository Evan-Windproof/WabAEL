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

Local files store plaintext. WabAEL creates directories with mode 0700
and files with mode 0600, rejects symlinks and unsafe file types, and
opens a directory-level lock before a write transaction. Existing files
must be owned by the current user, regular, and free of group or other
write permissions. Data management deletes only the named managed files
after confirmation. History, bookmarks, saved sessions, and the in-memory
cache are independently managed.
