# Downloads

Focus a regular web link and press `W` to download it. Opening an attachment
or a response the renderer cannot display offers the same action.
Edit the proposed absolute path, then confirm the destination. In private
mode, the prompt reminds you that the file will remain on disk.

The proposed name comes from a valid UTF-8 `filename*`, a safe `filename`,
the last component of the URL path, or `download`. Remote names cannot
contain path separators, traversal components, or terminal controls.
For a link selected directly with `W`, the proposal uses its URL
because no response has been fetched yet. The default directory uses
the XDG user directories file or falls back to `~/Downloads`. The browser
reads the directory setting as data without invoking a shell.

The directory must be owned by the user and cannot be writable by other
users. The browser opens each path component without following symbolic
links. It creates missing directories after the save path is approved.
There is no overwrite operation. To preserve an existing file, choose
a different destination name.

Each transfer streams to an exclusive 0600 temporary file in the same
directory. The default cap is 4 GiB. Transfers are published atomically
without replacing a destination created while the download was running.
Cancellation, unsuccessful transfers, and normal exit remove their
temporary file. The browser does not execute or unpack downloads.

Press `M` to open `wabael://downloads`. It shows transferred bytes,
total size when known, speed, estimated time, destination, and final
status. Esc cancels an active transfer. Failed or cancelled transfers
can be started anew from the manager when the transfer had no known
authentication state and its URL contains neither a query nor a fragment.
Clearing records leaves the files intact.
There is one transfer slot for navigation or a download. You can read
loaded documents or open internal pages while downloads run.
