#ifndef WABAEL_CONFIG_H
#define WABAEL_CONFIG_H

#include "search.h"
#include "storage.h"
#include "url.h"

enum config_key {
    CFG_HOME, CFG_TABS, CFG_RESTORE, CFG_CONFIRM_EXIT, CFG_PROVIDER, CFG_SEARCH,
    CFG_HISTORY, CFG_SESSION, CFG_HISTORY_LIMIT, CFG_THEME, CFG_BACKGROUND,
    CFG_FOREGROUND, CFG_SECONDARY, CFG_LINK, CFG_ACCENT, CFG_SELECTION, CFG_TAB,
    CFG_ERROR, CFG_WARNING, CFG_MATCH, CFG_CONNECT, CFG_TIMEOUT, CFG_REDIRECTS, CFG_COOKIES, CFG_DOWNLOAD_DIR,
    CFG_DOWNLOAD_LIMIT, CFG_DOWNLOAD_CONFIRM, CFG_COUNT
};

struct browser_config {
    char homepage[URL_MAX_LENGTH + 1], search_url[URL_MAX_LENGTH + 1], provider[128];
    int max_tabs, history_limit, connect_timeout, request_timeout, max_redirects;
    bool restore_session, confirm_exit, save_history, save_session;
    char cookies[12], download_directory[URL_MAX_LENGTH + 1];
    int max_file_size_mib;
    bool confirm_download;
    char theme[24], colors[10][16];
};

struct config_option {
    const char *section;
    const char *key;
    const char *label;
};

extern const struct config_option config_options[CFG_COUNT];
void config_defaults(struct browser_config *config);
bool config_set(struct browser_config *config, enum config_key key, const char *value);
void config_get(const struct browser_config *config, enum config_key key, char out[URL_MAX_LENGTH + 1]);
bool config_load(struct browser_config *config, const char *path);
bool config_save(const struct browser_config *config, const struct browser_config *base,
                 const char *path, bool reset);
char *ini_trim(char *text);

#endif
