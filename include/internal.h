#ifndef WABAEL_INTERNAL_H
#define WABAEL_INTERNAL_H

#include "profile.h"
#include "downloads.h"

enum internal_page { INTERNAL_NONE, INTERNAL_HOME, INTERNAL_SETTINGS, INTERNAL_BOOKMARKS,
                     INTERNAL_HISTORY, INTERNAL_ABOUT, INTERNAL_DATA, INTERNAL_DOWNLOADS,
                     INTERNAL_PAGEINFO, INTERNAL_UNKNOWN };
enum local_action { LOCAL_NONE, LOCAL_GO, LOCAL_SETTING, LOCAL_APPLY, LOCAL_SAVE, LOCAL_CANCEL,
                    LOCAL_DEFAULTS, LOCAL_FILTER, LOCAL_SORT, LOCAL_NEXT, LOCAL_PREVIOUS,
                    LOCAL_TITLE, LOCAL_URL, LOCAL_CATEGORY, LOCAL_DELETE, LOCAL_CLEAR,
                    LOCAL_CACHE, LOCAL_RESET_CONFIG, LOCAL_EDIT_KEY, LOCAL_RESET_KEYS,
                    LOCAL_COOKIES, LOCAL_DOWNLOAD_CANCEL, LOCAL_DOWNLOAD_CLEAR, LOCAL_DOWNLOAD_RETRY };

struct page_information {
    char title[256], requested[URL_MAX_LENGTH + 1], final[URL_MAX_LENGTH + 1];
    struct http_metadata metadata;
    size_t links, forms;
    bool valid;
};

struct local_view {
    const struct page_information *information;
    const struct downloads *downloads;
    struct browser_config *draft;
    char filter[128];
    size_t offset;
    bool sort_title;
    bool preview_theme;
};

struct browser_page;
enum internal_page internal_route(const char *url);
const char *internal_address(enum internal_page page);
struct browser_page *internal_build(const char *url, const struct browser_profile *profile,
                                    const struct local_view *view, size_t cache_count, size_t cache_bytes);

#endif
