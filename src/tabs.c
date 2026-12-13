#include "tabs.h"
#include "utils.h"

#include <stdlib.h>
#include <string.h>

struct browser_tab *tabs_current(const struct browser_tabs *tabs)
{
    return tabs->count ? tabs->items[tabs->current] : NULL;
}

struct navigation *tabs_loading(const struct browser_tabs *tabs)
{
    if (tabs->store.loading_tab) {
        for (size_t index = 0; index < tabs->count; ++index) {
            struct navigation *nav = &tabs->items[index]->nav;
            if (nav->tab_id == tabs->store.loading_tab) {
                return nav;
            }
        }
    }
    return NULL;
}

static void free_tab(struct browser_tab *tab)
{
    navigation_free(&tab->nav);
    find_free(&tab->find);
    free(tab->initial_url);
    free(tab);
}

bool tabs_new(struct browser_tabs *tabs, const char *url)
{
    struct browser_tab *previous = tabs_current(tabs);
    if (tabs->count == TAB_LIMIT || tabs->last_id == UINT64_MAX) {
        navigation_message(&previous->nav, "Tab limit reached", true);
        return false;
    }

    struct browser_tab *tab = calloc(1, sizeof(*tab));
    if (tab && url) {
        tab->initial_url = copy_string(url);
    }
    if (!tab || (url && !tab->initial_url)) {
        free(tab);
        if (previous) {
            navigation_message(&previous->nav, "Unable to allocate tab", true);
        }
        return false;
    }

    if (previous) {
        navigation_suspend(&previous->nav);
    }
    tab->nav = (struct navigation){
        .initial_url = tab->initial_url, .tab_id = ++tabs->last_id, .store = &tabs->store,
        .width = tabs->width, .active = true
    };
    tabs->current = tabs->count;
    tabs->items[tabs->count++] = tab;
    navigation_reload(&tab->nav);
    return true;
}

void tabs_switch(struct browser_tabs *tabs, size_t index)
{
    if (index < tabs->count && index != tabs->current) {
        navigation_suspend(&tabs_current(tabs)->nav);
        tabs->current = index;
        navigation_activate(&tabs_current(tabs)->nav, tabs->width);
    }
}

void tabs_close(struct browser_tabs *tabs)
{
    size_t index = tabs->current;
    free_tab(tabs->items[index]);
    --tabs->count;
    memmove(&tabs->items[index], &tabs->items[index + 1],
            (tabs->count - index) * sizeof(*tabs->items));
    if (!tabs->count) {
        tabs_new(tabs, NULL);
    } else {
        tabs->current = index < tabs->count ? index : tabs->count - 1;
        navigation_activate(&tabs_current(tabs)->nav, tabs->width);
    }
}

void tabs_free(struct browser_tabs *tabs)
{
    while (tabs->count) {
        free_tab(tabs->items[--tabs->count]);
    }
    cache_clear(&tabs->store.cache);
}
