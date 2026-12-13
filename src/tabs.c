#include "tabs.h"
#include "utils.h"
#include "home.h"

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

static bool add_tab(struct browser_tabs *tabs, const char *url, bool deferred)
{
    struct browser_tab *previous = tabs_current(tabs);
    size_t maximum = tabs->store.profile ? (size_t)tabs->store.profile->config.max_tabs : TAB_LIMIT;
    if (tabs->count >= maximum || tabs->last_id == UINT64_MAX) {
        if (previous) {
            navigation_message(&previous->nav, "Tab limit reached", true);
        }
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

    if (previous && !deferred) {
        navigation_suspend(&previous->nav);
    }
    tab->nav = (struct navigation){
        .initial_url = tab->initial_url, .tab_id = ++tabs->last_id, .store = &tabs->store,
        .width = tabs->width, .active = !deferred
    };
    tab->deferred = deferred;
    if (!deferred) {
        tabs->current = tabs->count;
        navigation_reload(&tab->nav);
    }
    tabs->items[tabs->count++] = tab;
    return true;
}

bool tabs_new(struct browser_tabs *tabs, const char *url)
{
    return add_tab(tabs, url, false);
}

void tabs_load_current(struct browser_tabs *tabs)
{
    struct browser_tab *tab = tabs_current(tabs);
    if (tab && tab->deferred && !tabs->store.loading_tab && !tabs->store.downloads.request) {
        tab->deferred = false;
        navigation_reload(&tab->nav);
    }
}

bool tabs_start(struct browser_tabs *tabs, const char *explicit_url)
{
    struct browser_profile *profile = tabs->store.profile;
    if (!explicit_url && profile && !profile->private_mode && profile->config.restore_session) {
        struct local_records saved;
        if (records_load(profile, SESSION, &saved) && saved.count) {
            size_t maximum = (size_t)profile->config.max_tabs;
            size_t active = 0;
            for (size_t i = 0; i < saved.count; ++i) {
                if (!strcmp(saved.items[i].group, "active")) {
                    active = i;
                }
            }
            size_t first = active >= maximum ? active + 1 - maximum : 0;
            for (size_t i = first; i < saved.count && tabs->count < maximum; ++i) {
                if (!add_tab(tabs, saved.items[i].url, true)) {
                    break;
                }
            }
            if (tabs->count) {
                tabs->current = active - first < tabs->count ? active - first : 0;
                navigation_activate(&tabs_current(tabs)->nav, tabs->width);
                tabs_load_current(tabs);
            }
        }
        records_free(&saved);
        if (tabs->count) {
            return true;
        }
    }
    return tabs_new(tabs, explicit_url ? explicit_url : profile ? profile->config.homepage : NULL);
}

bool tabs_save(const struct browser_tabs *tabs)
{
    const struct browser_profile *profile = tabs->store.profile;
    if (!profile || profile->private_mode || !profile->config.save_session || profile->session_cleared) {
        return true;
    }

    struct local_record items[TAB_LIMIT] = {0};
    struct local_records records = {.items = items};
    size_t active = 0;
    for (size_t i = 0; i < tabs->count; ++i) {
        const struct browser_tab *tab = tabs->items[i];
        const struct history_entry *entry = navigation_entry(&tab->nav);
        if (entry && entry->no_replay) continue;
        const char *source = entry ? entry->final_url : tab->deferred ? tab->initial_url : NULL;
        if (!source) {
            continue;
        }
        char *url = NULL;
        if (!strcmp(source, HOME_URL)) {
            url = copy_string(source);
        } else if (entry) {
            char *request = profile_url(entry->request_url, false);
            if (request) {
                url = profile_url(source, false);
            }
            free(request);
        } else {
            url = profile_url(source, false);
        }
        if (url) {
            if (i == tabs->current) {
                active = records.count;
            }
            items[records.count] = (struct local_record){records.count + 1, 0, "", url, ""};
            ++records.count;
        }
    }
    bool ok;
    if (!records.count) {
        ok = storage_clear(profile->records_file[SESSION], DATA_BYTES);
    } else {
        items[active].group = "active";
        ok = records_save_session(profile, &records);
    }
    for (size_t i = 0; i < records.count; ++i) {
        free(items[i].url);
    }
    return ok;
}

void tabs_switch(struct browser_tabs *tabs, size_t index)
{
    if (index < tabs->count && index != tabs->current) {
        navigation_suspend(&tabs_current(tabs)->nav);
        tabs->current = index;
        navigation_activate(&tabs_current(tabs)->nav, tabs->width);
        tabs_load_current(tabs);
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
        tabs_load_current(tabs);
    }
}

void tabs_free(struct browser_tabs *tabs)
{
    download_cancel(&tabs->store.downloads);
    download_clear(&tabs->store.downloads);
    while (tabs->count) {
        free_tab(tabs->items[--tabs->count]);
    }
    cache_clear(&tabs->store.cache);
}
