#ifndef WABAEL_KEYBINDINGS_H
#define WABAEL_KEYBINDINGS_H

#include <curses.h>
#include <stdbool.h>
#include <stddef.h>

#define ALT_BACK (KEY_MAX + 1)
#define ALT_FORWARD (KEY_MAX + 2)
#define TAB_NEXT (KEY_MAX + 3)
#define TAB_PREVIOUS (KEY_MAX + 4)
#define LINK_NEW_TAB (KEY_MAX + 5)
#define ALT_HOME (KEY_MAX + 6)
#define ALT_TAB_FIRST (KEY_MAX + 9)
#define PASTE_START (KEY_MAX + 7)
#define PASTE_END (KEY_MAX + 8)

#define BIND_ACTIONS 34
#define BIND_MAX 6
struct key_bindings {
    int keys[BIND_ACTIONS][BIND_MAX];
    unsigned count[BIND_ACTIONS];
};
int bindings_dispatch(const struct key_bindings *bindings, int key);
bool bindings_set(struct key_bindings *bindings, const char *assignment);
bool bindings_load(struct key_bindings *bindings, const char *path);
bool bindings_save(struct key_bindings *bindings, const char *path, const char *assignment);
void bindings_hint(const struct key_bindings *bindings, const char *action, const char *fallback,
                   char out[24]);

#endif
