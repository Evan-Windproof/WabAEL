#define _POSIX_C_SOURCE 200809L
#include "config.h"
#include "home.h"
#include "utils.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OPTION(section, name, label) {section, name, label}
const struct config_option config_options[CFG_COUNT] = {
    OPTION("browser", "homepage", "Homepage"), OPTION("browser", "max_tabs", "Maximum tabs"),
    OPTION("browser", "restore_session", "Restore session"), OPTION("browser", "confirm_exit", "Confirm exit"),
    OPTION("search", "provider", "Search provider"), OPTION("search", "url", "Search URL"),
    OPTION("privacy", "save_history", "Save history"), OPTION("privacy", "save_session", "Save session"),
    OPTION("history", "max_entries", "History limit"), OPTION("theme", "preset", "Theme preset"),
    OPTION("theme", "background", "Background"), OPTION("theme", "foreground", "Foreground"),
    OPTION("theme", "secondary", "Secondary"), OPTION("theme", "link", "Link"),
    OPTION("theme", "accent", "Accent"), OPTION("theme", "selection", "Selection"),
    OPTION("theme", "active_tab", "Active tab"), OPTION("theme", "error", "Error"),
    OPTION("theme", "warning", "Warning"), OPTION("theme", "match", "Find match"),
    OPTION("network", "connect_timeout", "Connect timeout"), OPTION("network", "request_timeout", "Request timeout"),
    OPTION("network", "max_redirects", "Maximum redirects"),
    OPTION("privacy", "cookies", "Cookies"),
    OPTION("downloads", "directory", "Download directory"),
    OPTION("downloads", "max_file_size_mib", "Download limit (MiB)"),
    OPTION("downloads", "confirm_download", "Confirm download")
};
#undef OPTION

enum field_type { TEXT, BOOL, NUMBER, COLOR };
struct field { size_t offset, size; enum field_type type; int min, max; };
#define FIELD(member, type, min, max) {offsetof(struct browser_config, member), sizeof(((struct browser_config *)0)->member), type, min, max}
static const struct field fields[CFG_COUNT] = {
    FIELD(homepage, TEXT, 0, 0), FIELD(max_tabs, NUMBER, 1, 16),
    FIELD(restore_session, BOOL, 0, 0), FIELD(confirm_exit, BOOL, 0, 0),
    FIELD(provider, TEXT, 0, 0), FIELD(search_url, TEXT, 0, 0),
    FIELD(save_history, BOOL, 0, 0), FIELD(save_session, BOOL, 0, 0),
    FIELD(history_limit, NUMBER, 1, 1000), FIELD(theme, TEXT, 0, 0),
    FIELD(colors[0], COLOR, 0, 0), FIELD(colors[1], COLOR, 0, 0),
    FIELD(colors[2], COLOR, 0, 0), FIELD(colors[3], COLOR, 0, 0),
    FIELD(colors[4], COLOR, 0, 0), FIELD(colors[5], COLOR, 0, 0),
    FIELD(colors[6], COLOR, 0, 0), FIELD(colors[7], COLOR, 0, 0),
    FIELD(colors[8], COLOR, 0, 0), FIELD(colors[9], COLOR, 0, 0),
    FIELD(connect_timeout, NUMBER, 1, 10), FIELD(request_timeout, NUMBER, 1, 30),
    FIELD(max_redirects, NUMBER, 0, 10), FIELD(cookies, TEXT, 0, 0),
    FIELD(download_directory, TEXT, 0, 0), FIELD(max_file_size_mib, NUMBER, 1, 4096),
    FIELD(confirm_download, BOOL, 0, 0)
};
#undef FIELD

void config_defaults(struct browser_config *config)
{
    *config = (struct browser_config){
        .homepage = HOME_URL, .provider = "DuckDuckGo Lite", .max_tabs = 16,
        .history_limit = 1000, .theme = "default", .connect_timeout = 10,
        .request_timeout = 30, .max_redirects = 10, .cookies = "session",
        .download_directory = "auto", .max_file_size_mib = 4096, .confirm_download = true,
        .colors = {"default", "#EEEFF1", "#A0A0A0", "#82BAFF", "#00B028",
                   "#28563D", "default", "#FF5555", "#E5C07B", "default"}
    };
    strcpy(config->search_url, search_default.url_template);
}

char *ini_trim(char *text)
{
    while (text_space((unsigned char)*text)) {
        ++text;
    }
    size_t length = strlen(text);
    while (length && text_space((unsigned char)text[length - 1])) {
        text[--length] = 0;
    }
    return text;
}

static bool valid_color(const char *value)
{
    static const char *const names[] = {"default", "black", "red", "green", "yellow",
                                        "blue", "magenta", "cyan", "white"};
    if (*value == '#') {
        return strlen(value) == 7 && strspn(value + 1, "0123456789abcdefABCDEF") == 6;
    }
    for (size_t i = 0; i < sizeof(names) / sizeof(*names); ++i) {
        if (!strcmp(value, names[i])) {
            return true;
        }
    }
    return false;
}

bool config_set(struct browser_config *config, enum config_key key, const char *value)
{
    if (key >= CFG_COUNT) {
        return false;
    }
    if (key == CFG_COOKIES && strcmp(value, "session") && strcmp(value, "disabled")) return false;
    if (key == CFG_DOWNLOAD_DIR && strcmp(value, "auto") && *value != '/') return false;
    const struct field *field = &fields[key];
    void *target = (char *)config + field->offset;
    if (field->type == BOOL) {
        if (strcmp(value, "true") && strcmp(value, "false")) {
            return false;
        }
        *(bool *)target = !strcmp(value, "true");
        return true;
    }
    if (field->type == NUMBER) {
        if (!*value || strlen(value) > 8 || strspn(value, "0123456789") != strlen(value)) {
            return false;
        }
        long n = strtol(value, NULL, 10);
        if (n < field->min || n > field->max) {
            return false;
        }
        *(int *)target = (int)n;
        return true;
    }

    size_t n = strlen(value);
    if (!n || n >= field->size || !utf8_valid((const unsigned char *)value, n)) {
        return false;
    }
    for (size_t i = 0; i < n; ++i) {
        unsigned char byte = (unsigned char)value[i];
        if (byte < 32 || byte == 127 || (byte == 0xc2 && i + 1 < n &&
            (unsigned char)value[i + 1] >= 0x80 && (unsigned char)value[i + 1] <= 0x9f)) {
            return false;
        }
    }
    if (key == CFG_HOME && strcmp(value, HOME_URL)) {
        char *normalized = NULL;
        bool ok = url_resolve(value, "", &normalized) == URL_OK;
        free(normalized);
        if (!ok) {
            return false;
        }
    } else if (key == CFG_SEARCH) {
        struct search_provider probe;
        if (!search_set_provider(&probe, value)) {
            return false;
        }
    } else if (key == CFG_THEME && strcmp(value, "default") && strcmp(value, "dark") &&
               strcmp(value, "monochrome") && strcmp(value, "high-contrast")) {
        return false;
    } else if (field->type == COLOR && !valid_color(value)) {
        return false;
    }
    memcpy(target, value, n + 1);
    return true;
}

void config_get(const struct browser_config *config, enum config_key key, char out[URL_MAX_LENGTH + 1])
{
    const struct field *field = &fields[key];
    const void *value = (const char *)config + field->offset;
    if (field->type == BOOL) {
        strcpy(out, *(const bool *)value ? "true" : "false");
    } else if (field->type == NUMBER) {
        snprintf(out, URL_MAX_LENGTH + 1, "%d", *(const int *)value);
    } else {
        strcpy(out, value);
    }
}

static int parse_line(char *line, char section[32], char **value)
{
    char *text = ini_trim(line);
    if (*text == '[') {
        size_t n = strlen(text);
        section[0] = 0;
        if (n > 2 && n - 2 < 32 && text[n - 1] == ']') {
            text[n - 1] = 0;
            strcpy(section, ini_trim(text + 1));
        }
    } else if (*text && *text != '#' && *text != ';') {
        char *equals = strchr(text, '=');
        if (equals) {
            *equals = 0;
            *value = ini_trim(equals + 1);
            for (int key = 0; key < CFG_COUNT; ++key) {
                if (!strcmp(config_options[key].section, section) &&
                    !strcmp(config_options[key].key, ini_trim(text))) {
                    return key;
                }
            }
        }
    }
    return -1;
}

bool config_load(struct browser_config *config, const char *path)
{
    char *data;
    size_t size;
    enum storage_result state = storage_read(path, CONFIG_BYTES, &data, &size);
    if (state != STORAGE_OK) {
        return state == STORAGE_MISSING;
    }
    char section[32] = "";
    bool valid = true;
    for (char *line = data; line;) {
        char *next = strchr(line, '\n');
        if (next) {
            *next++ = 0;
        }
        char *value = NULL;
        int key = parse_line(line, section, &value);
        if (key >= 0 && !config_set(config, (enum config_key)key, value)) {
            valid = false;
        }
        line = next;
    }
    free(data);
    return valid;
}

struct config_edit {
    const struct browser_config *config;
    bool changed[CFG_COUNT];
};

static bool rewrite_config(const char *old, size_t size, char **data, size_t *length, void *context)
{
    const struct config_edit *edit = context;
    FILE *out = open_memstream(data, length);
    char *scratch = malloc(size + 1);
    if (!out || !scratch) {
        if (out) {
            fclose(out);
        }
        free(scratch);
        return false;
    }
    char section[32] = "";
    for (size_t offset = 0; offset < size;) {
        const char *line = old + offset;
        const char *nl = memchr(line, '\n', size - offset);
        size_t n = nl ? (size_t)(nl - line) : size - offset;
        memcpy(scratch, line, n);
        scratch[n] = 0;
        char *value = NULL;
        int key = parse_line(scratch, section, &value);
        if (key < 0 || !edit->changed[key]) {
            fwrite(line, 1, n, out);
            fputc('\n', out);
        }
        offset += n + (nl != NULL);
    }
    char value[URL_MAX_LENGTH + 1];
    for (int key = 0; key < CFG_COUNT; ++key) {
        if (edit->changed[key]) {
            config_get(edit->config, (enum config_key)key, value);
            fprintf(out, "\n[%s]\n%s = %s\n", config_options[key].section, config_options[key].key, value);
        }
    }
    free(scratch);
    bool ok = !ferror(out);
    return fclose(out) == 0 && ok;
}

bool config_save(const struct browser_config *config, const struct browser_config *base,
                 const char *path, bool reset)
{
    struct config_edit edit = {.config = config};
    bool changed = false;
    for (int key = 0; key < CFG_COUNT; ++key) {
        char before[URL_MAX_LENGTH + 1], after[URL_MAX_LENGTH + 1];
        config_get(config, (enum config_key)key, after);
        config_get(base, (enum config_key)key, before);
        edit.changed[key] = reset || strcmp(before, after);
        changed |= edit.changed[key];
    }
    return !changed || storage_edit(path, CONFIG_BYTES, rewrite_config, &edit) ||
           (reset && storage_replace(path, CONFIG_BYTES, rewrite_config, &edit));
}
