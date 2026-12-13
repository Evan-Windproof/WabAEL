#ifndef WABAEL_NAVIGATION_H
#define WABAEL_NAVIGATION_H

#include "cache.h"
#include "layout.h"

#define HISTORY_LIMIT 32u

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
    struct reading_position position;
};

enum navigation_action { NAV_OPEN, NAV_HISTORY, NAV_RELOAD };

struct pending_navigation {
    struct http_request *request;
    char *url;
    enum navigation_action action;
    size_t index;
};

struct navigation {
    const char *initial_url;
    struct history_entry history[HISTORY_LIMIT];
    size_t count;
    size_t current;
    uint64_t last_id;
    struct browser_page *page;
    struct page_cache cache;
    struct text_layout layout;
    unsigned width;
    struct pending_navigation pending;
    char message[HTTP_ERROR_SIZE];
    bool error;
    bool changed;
};

const struct history_entry *navigation_entry(const struct navigation *nav);
struct reading_position *navigation_position(struct navigation *nav);
void navigation_message(struct navigation *nav, const char *message, bool error);
bool navigation_resize(struct navigation *nav, unsigned width);
void navigation_open_link(struct navigation *nav, size_t link);
void navigation_travel(struct navigation *nav, bool forward);
void navigation_reload(struct navigation *nav);
void navigation_cancel(struct navigation *nav);
void navigation_update(struct navigation *nav);
void navigation_free(struct navigation *nav);

#endif
