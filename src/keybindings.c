#define _POSIX_C_SOURCE 200809L
#include "keybindings.h"
#include "config.h"
#include "utils.h"

#include <stdlib.h>
#include <string.h>

static const struct {
    const char *action;
    int keys[BIND_MAX];
} defaults[BIND_ACTIONS] = {
    {"scroll_up", {'k', KEY_UP}}, {"scroll_down", {'j', KEY_DOWN}},
    {"page_up", {'b', KEY_PPAGE}}, {"page_down", {' ', KEY_NPAGE}},
    {"document_top", {'g', KEY_HOME}}, {"document_bottom", {'G', KEY_END}},
    {"next_link", {'\t'}}, {"previous_link", {KEY_BTAB}}, {"open_link", {'\n', '\r', KEY_ENTER}},
    {"back", {'[', ALT_BACK}}, {"forward", {']', ALT_FORWARD}}, {"reload", {'r', 'R'}},
    {"address", {12}}, {"new_tab", {'t', 20}}, {"close_tab", {'x', 23}},
    {"find", {'/', 6}}, {"find_next", {'n'}}, {"find_previous", {'N'}},
    {"bookmark_add", {4}}, {"bookmarks", {'B'}}, {"settings", {'S'}}, {"history", {'Y', 8}},
    {"quit", {'q', 'Q'}}, {"home", {'H', ALT_HOME}}, {"next_tab", {'}', TAB_NEXT}},
    {"previous_tab", {'{', TAB_PREVIOUS}}, {"open_new_tab", {'T', LINK_NEW_TAB}},
    {"data", {'D'}}, {"about", {'A'}}, {"home_local", {'I'}}, {"download", {'W'}},
    {"downloads", {'M'}}, {"page_info", {'i'}}, {"authenticate", {'U'}}
};

static size_t find_action(const char *name)
{
    size_t i = 0;
    while (i < BIND_ACTIONS && strcmp(defaults[i].action, name)) {
        ++i;
    }
    return i;
}

static const struct {const char *name; int key;} named[] = {
    {"Space", ' '}, {"Tab", '\t'}, {"Shift+Tab", KEY_BTAB}, {"Enter", '\n'},
    {"Up", KEY_UP}, {"Down", KEY_DOWN}, {"Left", KEY_LEFT}, {"Right", KEY_RIGHT},
    {"PageUp", KEY_PPAGE}, {"PageDown", KEY_NPAGE}, {"Home", KEY_HOME}, {"End", KEY_END},
    {"Delete", KEY_DC}, {"Backspace", KEY_BACKSPACE},
    {"Ctrl+Tab", TAB_NEXT}, {"Ctrl+Shift+Tab", TAB_PREVIOUS}, {"Shift+Enter", LINK_NEW_TAB}
};

static int parse_key(const char *token)
{
    size_t n = strlen(token);
    if (n == 1 && (unsigned char)*token >= 33 && (unsigned char)*token < 127) {
        return (unsigned char)*token;
    }
    if (n == 6 && ascii_equal(token, "Ctrl+", 5)) {
        unsigned char letter = (unsigned char)token[5];
        if (letter >= 'a' && letter <= 'z') {
            letter -= 'a' - 'A';
        }
        return letter >= 'A' && letter <= 'Z' ? letter - 'A' + 1 : 0;
    }
    if (n >= 2 && n <= 3 && *token == 'F' && strspn(token + 1, "0123456789") == n - 1) {
        long i = strtol(token + 1, NULL, 10);
        return i >= 1 && i <= 12 ? KEY_F((int)i) : 0;
    }
    for (size_t i = 0; i < sizeof(named) / sizeof(*named); ++i) {
        if (!strcmp(token, named[i].name)) {
            return named[i].key;
        }
    }
    return 0;
}

static bool conflict(const struct key_bindings *bindings, size_t action, int key)
{
    if (!key || key == 3 || key == 27 || (key >= '0' && key <= '9') ||
        key == KEY_LEFT || key == KEY_RIGHT) {
        return true;
    }
    for (size_t i = 0; i < BIND_ACTIONS; ++i) {
        if (i == action) {
            continue;
        }
        for (size_t j = 0; j < BIND_MAX; ++j) {
            if (defaults[i].keys[j] == key || (j < bindings->count[i] && bindings->keys[i][j] == key)) {
                return true;
            }
        }
    }
    return false;
}

bool bindings_set(struct key_bindings *bindings, const char *assignment)
{
    char buffer[256];
    if (strlen(assignment) >= sizeof(buffer) || strchr(assignment, '\n') || strchr(assignment, '\r')) {
        return false;
    }
    strcpy(buffer, assignment);
    char *value = strchr(buffer, '=');
    if (!value) {
        return false;
    }
    *value++ = 0;
    size_t action = find_action(ini_trim(buffer));
    if (action == BIND_ACTIONS) {
        return false;
    }
    int keys[BIND_MAX] = {0};
    unsigned count = 0;
    value = ini_trim(value);
    if (*value) {
        for (char *part = value; part;) {
            char *next = strchr(part, ',');
            if (next) {
                *next++ = 0;
            }
            int key = parse_key(ini_trim(part));
            if (count == BIND_MAX || conflict(bindings, action, key)) {
                return false;
            }
            for (unsigned i = 0; i < count; ++i) {
                if (keys[i] == key) {
                    return false;
                }
            }
            keys[count++] = key;
            part = next;
        }
    }
    memcpy(bindings->keys[action], keys, sizeof(keys));
    bindings->count[action] = count;
    return true;
}

int bindings_dispatch(const struct key_bindings *bindings, int key)
{
    for (size_t i = 0; i < BIND_ACTIONS; ++i) {
        for (unsigned j = 0; j < bindings->count[i]; ++j) {
            if (bindings->keys[i][j] == key) {
                return defaults[i].keys[0];
            }
        }
    }
    for (size_t i = 0; i < BIND_ACTIONS; ++i) {
        if (bindings->count[i]) {
            for (size_t j = 0; j < BIND_MAX && defaults[i].keys[j]; ++j) {
                if (defaults[i].keys[j] == key) {
                    return -1;
                }
            }
        }
    }
    return key;
}

static bool read_bindings(char *data, struct key_bindings *bindings)
{
    bool section = false;
    bool ok = true;
    for (char *line = data; line;) {
        char *next = strchr(line, '\n');
        if (next) {
            *next++ = 0;
        }
        char *text = ini_trim(line);
        if (*text == '[') {
            section = !strcmp(text, "[keybindings]");
        } else if (section && *text && *text != '#' && *text != ';' && !bindings_set(bindings, text)) {
            ok = false;
        }
        line = next;
    }
    return ok;
}

bool bindings_load(struct key_bindings *bindings, const char *path)
{
    *bindings = (struct key_bindings){0};
    char *data;
    size_t size;
    enum storage_result state = storage_read(path, CONFIG_BYTES, &data, &size);
    if (state != STORAGE_OK) {
        return state == STORAGE_MISSING;
    }
    bool ok = read_bindings(data, bindings);
    free(data);
    return ok;
}

struct binding_edit { struct key_bindings *bindings; const char *assignment; };
static bool append_binding(const char *old, size_t size, char **data, size_t *length, void *context)
{
    struct binding_edit *edit = context;
    char *copy = copy_string(old);
    if (!copy) {
        return false;
    }
    read_bindings(copy, edit->bindings);
    free(copy);
    if (!bindings_set(edit->bindings, edit->assignment)) {
        return false;
    }
    *data = malloc(size + strlen(edit->assignment) + 32);
    if (!*data) {
        return false;
    }
    memcpy(*data, old, size);
    int n = sprintf(*data + size, "\n[keybindings]\n%s\n", edit->assignment);
    *length = size + (size_t)n;
    return true;
}

bool bindings_save(struct key_bindings *bindings, const char *path, const char *assignment)
{
    struct key_bindings updated = {0};
    struct binding_edit edit = {&updated, assignment};
    if (!storage_edit(path, CONFIG_BYTES, append_binding, &edit)) {
        return false;
    }
    *bindings = updated;
    return true;
}

void bindings_hint(const struct key_bindings *bindings, const char *action, const char *fallback,
                   char out[24])
{
    size_t index = find_action(action);
    if (index == BIND_ACTIONS || !bindings->count[index]) {
        snprintf(out, 24, "%s", fallback);
        return;
    }
    int key = bindings->keys[index][0];
    for (size_t i = 0; i < sizeof(named) / sizeof(*named); ++i) {
        if (named[i].key == key) {
            snprintf(out, 24, "%s", named[i].name);
            return;
        }
    }
    if (key >= 1 && key <= 26) {
        snprintf(out, 24, "Ctrl+%c", 'A' + key - 1);
    } else if (key >= KEY_F(1) && key <= KEY_F(12)) {
        snprintf(out, 24, "F%d", key - KEY_F(0));
    } else {
        snprintf(out, 24, "%c", key);
    }
}
