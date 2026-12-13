# HTML forms

Tab and Shift+Tab move through links and controls in document order. Enter
edits a field, opens a selection list, or activates a button. Space toggles
a focused checkbox or selects a radio button. Up and Down move through
options. In a multiple-select list, Space toggles an option and Enter
saves the selection. Esc abandons the active editor or confirmation.
Use Ctrl+O to add a line in a textarea and Enter to finish editing.

WabAEL supports text, password, search, email, URL, telephone, number,
hidden, checkbox, radio, textarea, single and multiple selection, and
submit and reset controls. Ordinary buttons have no script behavior.
Disabled controls are excluded from submissions. Read-only values are
included and cannot be edited. Hidden fields are included without
appearing in the terminal. WabAEL follows explicit form associations
and resolves action URLs against the HTML base or final response URL.

GET replaces the action query with URL-encoded successful controls. POST
uses `application/x-www-form-urlencoded`. Both keep document order,
duplicate field names, empty values, and selected options. Each submission
requires confirmation and identifies the destination, a cross-origin
action, and an HTTPS downgrade. Password fields use masked input. Password
submission requires POST and HTTPS.

The browser checks basic `required` constraints, HTML `maxlength` in
UTF-16 units, and numeric syntax. Full HTML constraint validation,
scripted controls, file uploads, button-level submission overrides,
and other encodings are unavailable. An unsupported named control or
an unsupported submission mode produces a diagnostic. Server-supplied
password defaults are ignored. Browser-side autocomplete is unavailable.

A redirect with 301, 302, or 303 changes POST to GET. A same-origin
307 or 308 keeps the method and body. WabAEL blocks cross-origin
redirects in the form submission chain. Refresh offers to go back to
the previous page, where the original form can be submitted again.
Back and Forward never replay a form submission. Edited forms stay
with their current tabs within the inactive form memory budget. Leaving
a document discards its form state, and switching tabs clears its
password fields. Form and Basic Authentication responses are omitted
from persistent history, bookmarks, saved sessions, and the normal
page cache.

In dump mode, linked destinations remain available as text. Form controls
have no interactive behavior and password values are not rendered.
