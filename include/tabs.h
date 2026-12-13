#ifndef WABAEL_TABS_H
#define WABAEL_TABS_H

#include "find.h"
#include "navigation.h"

#define TAB_LIMIT 16u

struct browser_tab {
    struct navigation nav;
    struct page_find find;
    char *initial_url;
};

struct browser_tabs {
    struct browser_tab *items[TAB_LIMIT];
    size_t count;
    size_t current;
    uint64_t last_id;
    unsigned width;
    struct navigation_store store;
};

struct browser_tab *tabs_current(const struct browser_tabs *tabs);
struct navigation *tabs_loading(const struct browser_tabs *tabs);
bool tabs_new(struct browser_tabs *tabs, const char *url);
void tabs_switch(struct browser_tabs *tabs, size_t index);
void tabs_close(struct browser_tabs *tabs);
void tabs_free(struct browser_tabs *tabs);

#endif
