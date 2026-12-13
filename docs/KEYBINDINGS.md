# Keybindings

Place overrides in `$XDG_CONFIG_HOME/wabael/keybindings.ini`, or use
**Edit keybinding** in Settings. An assignment replaces the browsing
shortcuts for that action. Comma-separated values add alternatives.
An empty right-hand side restores the defaults for that action.
Unknown actions, invalid keys, duplicate keys, and conflicts are
rejected while valid bindings remain active. Existing default keys
and numeric navigation are reserved for their respective actions.
Ctrl+C and Esc are always available. Input editors retain their own
keymaps. The status bar shows the effective address, tab, find, and
quit shortcuts when space permits.

```ini
[keybindings]
address = Ctrl+L, F2
settings = S, F3
```

Use a printable ASCII character or a name such as `Tab`, `Shift+Tab`,
`Enter`, `Space`, `Up`, `Down`, `PageUp`, `PageDown`, `Home`, `End`,
`F1`–`F12`, or `Ctrl+L`. Supported modified terminal keys include
`Ctrl+Tab`, `Ctrl+Shift+Tab`, and `Shift+Enter`. The brace and single-key
alternatives work on terminals with limited modified key encodings.

| Action | Defaults |
| --- | --- |
| `scroll_up`, `scroll_down` | Up / k; Down / j |
| `page_up`, `page_down` | PageUp / b; PageDown / Space |
| `document_top`, `document_bottom` | Home / g; End / G |
| `next_link`, `previous_link`, `open_link` | Tab; Shift+Tab; Enter |
| `back`, `forward`, `reload` | [ / Alt+Left; ] / Alt+Right; r / R |
| `address`, `find`, `find_next`, `find_previous` | Ctrl+L; / / Ctrl+F; n; N |
| `new_tab`, `close_tab` | t / Ctrl+T; x / Ctrl+W |
| `next_tab`, `previous_tab`, `open_new_tab` | } / Ctrl+Tab; { / Ctrl+Shift+Tab; T / Shift+Enter |
| `home`, `home_local` | H / Alt+Home; I |
| `bookmark_add`, `bookmarks`, `history` | Ctrl+D; B; Y / Ctrl+H |
| `settings`, `data`, `about` | S; D; A |
| `download`, `downloads`, `page_info`, `authenticate` | W / M / i / U |
| `quit` | q / Q |

Alt+1–9 selects a numbered tab. Type a link number then Enter to open
that link or activate a local menu action. Left and Right page through a
link preview. In the address and find editors, arrows, Home/End, Ctrl+A/E,
Backspace/Delete, Ctrl+U, and Ctrl+W edit text.

To reset the file, use **Restore default keybindings** in Settings or
Browsing data, and confirm. Private mode loads existing bindings and
disables writes.
