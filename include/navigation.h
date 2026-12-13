#ifndef WABAEL_NAVIGATION_H
#define WABAEL_NAVIGATION_H

#include "cache.h"
#include "layout.h"
#include "search.h"

#define HISTORY_LIMIT 32u
#define RESIDENT_BYTES (64u * 1024u * 1024u)
#define FIND_RESERVE (1024u * 1024u)

struct navigation_store {
    struct page_cache cache;
    struct downloads downloads;
    uint64_t cookie_epoch;
    uint64_t last_document;
    uint64_t loading_tab;
    size_t active_bytes, inactive_form_bytes;
    const struct search_provider *provider;
    struct browser_profile *profile;
};

struct reading_position {
    size_t offset;
    size_t link;
};

struct history_entry {
    char *request_url;
    char *final_url;
    char title[256];
    uint64_t document_id;
    long status;
    bool no_replay;
    struct reading_position position;
};

enum navigation_action { NAV_OPEN, NAV_HISTORY, NAV_RELOAD };

struct pending_navigation {
    struct http_request *request;
    char *url;
    enum navigation_action action;
    size_t index;
    bool no_replay, authentication;
};

struct navigation {
    const char *initial_url;
    struct history_entry history[HISTORY_LIMIT];
    size_t count;
    size_t current;
    uint64_t tab_id;
    struct navigation_store *store;
    struct browser_page *page;
    struct browser_page *inactive_form;
    struct text_layout layout;
    unsigned width;
    struct pending_navigation pending;
    char message[HTTP_ERROR_SIZE];
    bool error;
    bool changed;
    bool active;
    bool needs_restore;
    struct local_view local;
    char *offer;
    struct http_metadata offer_meta;
    unsigned auth_attempts;
    struct page_information *information;
};

const struct history_entry *navigation_entry(const struct navigation *nav);
struct reading_position *navigation_position(struct navigation *nav);
void navigation_message(struct navigation *nav, const char *message, bool error);
bool navigation_resize(struct navigation *nav, unsigned width);
void navigation_activate(struct navigation *nav, unsigned width);
void navigation_suspend(struct navigation *nav);
void navigation_restore(struct navigation *nav);
void navigation_local(struct navigation *nav, const char *url);
void navigation_refresh_local(struct navigation *nav);
void navigation_home(struct navigation *nav);
bool navigation_is_home(const struct navigation *nav);
void navigation_request(struct navigation *nav, const char *url, const struct http_options *options);
void navigation_info(struct navigation *nav);
void navigation_sync_cookies(struct navigation_store *store);
void navigation_open_url(struct navigation *nav, const char *target);
void navigation_open_link(struct navigation *nav, size_t link);
void navigation_travel(struct navigation *nav, bool forward);
void navigation_reload(struct navigation *nav);
void navigation_cancel(struct navigation *nav);
void navigation_update(struct navigation *nav);
void navigation_free(struct navigation *nav);

#endif
