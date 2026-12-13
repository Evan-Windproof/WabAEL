# Threat model

Protect the integrity of the terminal, local files, navigation state and
confirmed user actions. Limit disclosure of credentials, submitted fields,
cookies and browsing data. Keep input, rendering and transfers responsive
within explicit budgets.

| Boundary | Input and possible failure | Controls |
| --- | --- | --- |
| Network | A server controls redirects, compressed bytes, headers, cookies and suggested names. Connections can stall or end early. | libcurl protocol restrictions, TLS verification, time and byte budgets, cancellation and no-replace download publication |
| Document | HTML controls the structure, labels, links, form defaults and destinations. A page can imitate browser text. | libxml2 with external loading denied, bounded traversal, typed focus records and explicit submission |
| Terminal | Untrusted text, pasted bytes, resize and interrupted input may affect display or commands. | Separate edit modes, UTF-8 boundaries, filtered output, ncursesw drawing and signal cleanup |
| Browser actions | User commands can navigate, clear state and approve writes. | Local source tag and typed action, confirmation and private-mode write checks |
| Files | INI and TSV can be corrupt. Directories may contain symlinks or be shared by writers. | Checked directory descriptors, file types and ownership, bounded reads, cooperative locking and atomic publication |

The process trusts its executable, libraries, locale and terminfo installation,
CA store, environment including proxy settings, OS, kernel filesystem semantics
and terminal emulator. A hostile same-UID process, compromised dependencies,
traffic analysis, social engineering, swap, core dumps and forensic recovery
are outside the protection boundary. Private browsing limits browser records.
It cannot hide network activity. Downloads remain user-controlled files.
