#include "navigation.h"
#include "home.h"
#include "url.h"
#include "utils.h"
#include "cookies.h"

#include <stdlib.h>
#include <string.h>

const struct history_entry *navigation_entry(const struct navigation *nav)
{
    return nav->count ? &nav->history[nav->current] : NULL;
}

struct reading_position *navigation_position(struct navigation *nav)
{
    return nav->count ? &nav->history[nav->current].position : NULL;
}

void navigation_message(struct navigation *nav, const char *message, bool error)
{
    snprintf(nav->message, sizeof(nav->message), "%s", message);
    nav->error = error;
}

static void entry_free(struct history_entry *entry)
{
    secure_free(entry->request_url);
    secure_free(entry->final_url);
}

static bool history_references(const struct navigation *nav, uint64_t id)
{
    for (size_t index = 0; index < nav->count; ++index) {
        if (nav->history[index].document_id == id) {
            return true;
        }
    }
    return false;
}

static void discard_if_unreferenced(struct navigation *nav, uint64_t id)
{
    if (!history_references(nav, id)) {
        page_free(cache_take(&nav->store->cache, id));
    }
}

static void append_history(struct navigation *nav, struct history_entry entry)
{
    while (nav->count && nav->count > nav->current + 1) {
        struct history_entry *removed = &nav->history[--nav->count];
        uint64_t id = removed->document_id;
        entry_free(removed);
        discard_if_unreferenced(nav, id);
    }
    if (nav->count == HISTORY_LIMIT) {
        uint64_t id = nav->history[0].document_id;
        entry_free(&nav->history[0]);
        --nav->count;
        memmove(nav->history, nav->history + 1, nav->count * sizeof(*nav->history));
        discard_if_unreferenced(nav, id);
    }
    nav->current = nav->count++;
    nav->history[nav->current] = entry;
}

static void replace_history(struct navigation *nav, size_t index, struct history_entry entry)
{
    uint64_t previous_id = nav->history[index].document_id;
    entry_free(&nav->history[index]);
    nav->history[index] = entry;
    nav->current = index;
    discard_if_unreferenced(nav, previous_id);
}

static bool make_entry(struct history_entry *entry, const char *requested, const char *final,
                       const struct browser_page *page, uint64_t id, struct reading_position pos)
{
    *entry = (struct history_entry){
        .request_url = copy_string(requested), .final_url = copy_string(final),
        .document_id = id, .status = page->status, .position = pos
    };
    memcpy(entry->title, page->document.title, sizeof(entry->title));
    if (!entry->request_url || !entry->final_url) {
        entry_free(entry);
        return false;
    }
    return true;
}

static void retain_previous(struct navigation *nav, struct browser_page *old, uint64_t old_id)
{
    if (old) {
        if (old->source > INTERNAL_HOME || old->document.forms || old->no_cache ||
            (!old->source && old->cookie_epoch != cookies_generation())) {
            page_free(old);
        } else if (history_references(nav, old_id)) {
            cache_put(&nav->store->cache, old_id, old);
        } else {
            page_free(old);
        }
    }
}

#define INACTIVE_FORM_BYTES (8u * 1024u * 1024u)

static struct browser_page *take_inactive_form(struct navigation *nav)
{
    struct browser_page *page = nav->inactive_form;
    if (page) {
        nav->store->inactive_form_bytes -= page_memory(page);
        nav->inactive_form = NULL;
    }
    return page;
}

static void suspend_current_page(struct navigation *nav, struct browser_page *page, uint64_t id)
{
    size_t other_active = nav->active ? 0 : nav->store->active_bytes;
    if (page->document.forms && !page->no_cache && page->cookie_epoch == cookies_generation() &&
        other_active + FIND_RESERVE + nav->store->inactive_form_bytes + page_memory(page) <= RESIDENT_BYTES &&
        page_memory(page) <= INACTIVE_FORM_BYTES - nav->store->inactive_form_bytes) {
        forms_clear_passwords(page->document.forms);
        nav->inactive_form = page;
        nav->store->inactive_form_bytes += page_memory(page);
    } else {
        retain_previous(nav, page, id);
    }
}

static bool build_layout(struct navigation *nav, const struct browser_page *page,
                         struct text_layout *layout, unsigned width)
{
    size_t reserved = nav->store->inactive_form_bytes + FIND_RESERVE;
    if (layout_reflow(layout, &page->document, width) &&
        page_memory(page) + layout->capacity * sizeof(*layout->lines) <= RESIDENT_BYTES - reserved) {
        return true;
    }
    layout_free(layout);
    navigation_message(nav, "unable to lay out page within resource limits", true);
    return false;
}

static void enforce_budget(struct navigation *nav)
{
    if (nav->active) {
        nav->store->active_bytes = (nav->page ? page_memory(nav->page) : 0) +
                                   nav->layout.capacity * sizeof(*nav->layout.lines);
    }
    size_t used = nav->store->active_bytes + nav->store->inactive_form_bytes + FIND_RESERVE;
    cache_trim(&nav->store->cache, used < RESIDENT_BYTES ? RESIDENT_BYTES - used : 0);
}

bool navigation_resize(struct navigation *nav, unsigned width)
{
    if (nav->width != width && nav->page) {
        struct text_layout layout = {0};
        if (!build_layout(nav, nav->page, &layout, width)) {
            return false;
        }
        layout_free(&nav->layout);
        nav->layout = layout;
    }
    nav->width = width;
    enforce_budget(nav);
    return true;
}

void navigation_sync_cookies(struct navigation_store *store)
{
    uint64_t current = cookies_generation();
    if (store->cookie_epoch != current) {
        cache_clear(&store->cache);
        store->cookie_epoch = current;
    }
}

static void start_options(struct navigation *nav, const char *url, enum navigation_action action,
                          size_t index, const struct http_options *options)
{
    if (nav->pending.request) {
        return;
    }

    if (nav->store->downloads.request) {
        navigation_message(nav, "A download is running | M Downloads", false);
        return;
    }
    if (nav->store->loading_tab) {
        navigation_message(nav, "Another tab is loading", false);
        return;
    }

    char *validated = NULL;
    /* Resolve an absolute URL against itself to require an explicit HTTP(S) scheme. */
    if (url_resolve(url, "", &validated) != URL_OK) {
        navigation_message(nav, "invalid HTTP or HTTPS target", true);
        return;
    }
    free(validated);
    char *copy = profile_url(url, true);
    if (!copy) {
        navigation_message(nav, "unable to allocate request URL", true);
        return;
    }
    struct http_request *request = http_start_options(copy, options, nav->message);
    if (!request) {
        free(copy);
        nav->error = true;
        return;
    }
    nav->pending = (struct pending_navigation){request, copy, action, index,
                    options->sensitive || options->post || options->username, options->username != NULL};
    if (!options->username) nav->auth_attempts = 0;
    secure_free(nav->offer);
    nav->offer = NULL;
    nav->offer_meta = (struct http_metadata){0};
    nav->store->loading_tab = nav->tab_id;
    navigation_message(nav, "", false);
}

static void start(struct navigation *nav, const char *url, enum navigation_action action, size_t index)
{
    start_options(nav, url, action, index, &(struct http_options){.session = true});
}

void navigation_request(struct navigation *nav, const char *url, const struct http_options *options)
{
    start_options(nav, url, NAV_OPEN, 0, options);
}

static void jump_anchor(struct navigation *nav, const char *target, const char *fragment)
{
    struct reading_position position = {0};
    if (!rendered_anchor_offset(&nav->page->document, fragment, &position.offset)) {
        navigation_message(nav, "Anchor not found", true);
        return;
    }
    const struct history_entry *current = navigation_entry(nav);
    struct history_entry entry;
    if (!current) return;
    const char *request = current->no_replay ? current->request_url : target;
    const char *final = current->no_replay ? current->final_url : target;
    if (!make_entry(&entry, request, final, nav->page, current->document_id, position)) {
        navigation_message(nav, "unable to allocate history entry", true);
        return;
    }
    entry.no_replay = current->no_replay;
    append_history(nav, entry);
    nav->changed = true;
    navigation_message(nav, "", false);
}

void navigation_open_url(struct navigation *nav, const char *target)
{
    if (nav->pending.request) {
        return;
    }
    const char *fragment = strchr(target, '#');
    if (nav->page && fragment && url_same_document(target, nav->page->url)) {
        jump_anchor(nav, target, fragment + 1);
    } else {
        start(nav, target, NAV_OPEN, 0);
    }
}

void navigation_open_link(struct navigation *nav, size_t number)
{
    if (!nav->page || number == 0 || number > nav->page->document.link_count) {
        navigation_message(nav, "Link number not found", true);
        return;
    }
    navigation_open_url(nav, nav->page->document.links[number - 1].url);
}

static void visit_local(struct navigation *nav, const char *url, enum navigation_action action, size_t index);

void navigation_travel(struct navigation *nav, bool forward)
{
    if (nav->pending.request) {
        return;
    }
    if (!nav->count || (forward ? nav->current + 1 == nav->count : nav->current == 0)) {
        navigation_message(nav, forward ? "No forward page" : "No back page", false);
        return;
    }
    size_t index = forward ? nav->current + 1 : nav->current - 1;
    const struct history_entry *target = &nav->history[index];
    navigation_sync_cookies(nav->store);
    if (target->no_replay && (!nav->page || target->document_id != navigation_entry(nav)->document_id)) {
        /* Move the history cursor without issuing a network request. */
        retain_previous(nav, nav->page, navigation_entry(nav)->document_id);
        nav->page = NULL;
        layout_free(&nav->layout);
        nav->current = index;
        nav->changed = true;
        nav->needs_restore = false;
        enforce_budget(nav);
        navigation_message(nav, "Request was not replayed | Return to the form to submit again", false);
        return;
    }
    if (internal_route(target->request_url)) {
        visit_local(nav, target->request_url, NAV_HISTORY, index);
        return;
    }
    uint64_t old_id = navigation_entry(nav)->document_id;
    if (!nav->page || target->document_id != old_id) {
        const struct browser_page *cached = cache_peek(&nav->store->cache, target->document_id);
        if (!cached) {
            start(nav, target->request_url, NAV_HISTORY, index);
            return;
        }
        struct text_layout layout = {0};
        if (!build_layout(nav, cached, &layout, nav->width)) {
            return;
        }
        struct browser_page *old = nav->page;
        nav->page = cache_take(&nav->store->cache, target->document_id);
        layout_free(&nav->layout);
        nav->layout = layout;
        retain_previous(nav, old, old_id);
    }

    nav->current = index;
    nav->needs_restore = false;
    nav->changed = true;
    enforce_budget(nav);
    navigation_message(nav, "", false);
}

void navigation_reload(struct navigation *nav)
{
    if (nav->pending.request) {
        return;
    }
    const struct history_entry *entry = navigation_entry(nav);
    if (entry && entry->no_replay) {
        navigation_message(nav, "Reload requires a new submission | Return to the form", false);
        return;
    }
    const char *url = entry ? entry->request_url : nav->initial_url;
    if (!url || internal_route(url)) {
        visit_local(nav, url ? url : HOME_URL, entry ? NAV_RELOAD : NAV_OPEN, nav->current);
    } else {
        start(nav, url, entry ? NAV_RELOAD : NAV_OPEN, nav->current);
    }
}

static void clear_request(struct navigation *nav)
{
    if (nav->pending.request) {
        http_request_free(nav->pending.request);
        nav->store->loading_tab = 0;
    }
    secure_free(nav->pending.url);
    nav->pending = (struct pending_navigation){0};
}

void navigation_cancel(struct navigation *nav)
{
    if (nav->pending.request) {
        clear_request(nav);
        navigation_message(nav, "Request cancelled", false);
    }
}

static char *final_url(const char *effective, const char *requested)
{
    const char *fragment = strchr(requested, '#');
    if (!fragment || strchr(effective, '#')) {
        return copy_string(effective);
    }
    size_t length = strlen(effective);
    size_t suffix = strlen(fragment);
    if (suffix > URL_MAX_LENGTH - length) {
        return NULL;
    }
    char *result = malloc(length + suffix + 1);
    if (result) {
        memcpy(result, effective, length);
        memcpy(result + length, fragment, suffix + 1);
    }
    return result;
}

static void commit_response(struct navigation *nav, struct browser_page *page,
                            const char *requested, enum navigation_action action, size_t index)
{
    struct text_layout layout = {0};
    char *effective = final_url(page->url, requested);
    if (!effective || nav->store->last_document == UINT64_MAX) {
        navigation_message(nav, "unable to save final URL or history", true);
        free(effective);
        page_free(page);
        return;
    }
    if (nav->active && !build_layout(nav, page, &layout, nav->width)) {
        free(effective);
        page_free(page);
        return;
    }

    struct reading_position pos = {0};
    bool missing_anchor = false;
    if (action != NAV_OPEN) {
        pos = nav->history[index].position;
        if (pos.offset > page->document.length) {
            pos.offset = page->document.length;
        }
        if (page->source) {
            pos.link = 0;
        } else if (action == NAV_RELOAD && nav->page && pos.link) {
            const char *selected = nav->page->document.links[pos.link - 1].url;
            pos.link = 0;
            for (size_t link = 0; link < page->document.link_count; ++link) {
                if (strcmp(page->document.links[link].url, selected) == 0) {
                    pos.link = link + 1;
                    break;
                }
            }
        } else if (pos.link > page->document.link_count) {
            pos.link = 0;
        }
    } else {
        const char *fragment = strchr(effective, '#');
        missing_anchor = fragment && !rendered_anchor_offset(&page->document, fragment + 1,
                                                             &pos.offset);
    }

    struct history_entry entry;
    uint64_t id = nav->store->last_document + 1;
    if (!make_entry(&entry, requested, effective, page, id, pos)) {
        navigation_message(nav, "unable to allocate history entry", true);
        layout_free(&layout);
        free(effective);
        page_free(page);
        return;
    }
    entry.no_replay = page->no_cache;
    if (entry.no_replay) {
        char *urls[] = {entry.request_url, entry.final_url};
        for (size_t i = 0; i < sizeof(urls) / sizeof(*urls); ++i) {
            size_t start = strcspn(urls[i], "?#");
            secure_clear(urls[i] + start, strlen(urls[i] + start));
        }
    }
    secure_free(effective);

    const struct history_entry *previous = navigation_entry(nav);
    uint64_t old_id = previous ? previous->document_id : 0;
    struct browser_page *old = nav->page;
    if (action == NAV_OPEN) {
        append_history(nav, entry);
    } else {
        replace_history(nav, index, entry);
    }
    nav->store->last_document = id;
    nav->page = nav->active ? page : NULL;
    layout_free(&nav->layout);
    nav->layout = layout;
    retain_previous(nav, old, old_id);
    if (!nav->active) {
        page_free(take_inactive_form(nav));
        suspend_current_page(nav, page, id);
    }
    nav->needs_restore = false;
    nav->changed = true;
    enforce_budget(nav);
    navigation_message(nav, missing_anchor ? "Anchor not found" : "", missing_anchor);
}

void navigation_update(struct navigation *nav)
{
    struct http_response response = {0};
    enum http_result result = http_update(nav->pending.request, &response, nav->message);
    if (result == HTTP_PENDING) {
        return;
    }
    navigation_sync_cookies(nav->store);
    if (result == HTTP_DONE) {
        struct browser_page *page = page_create(&response, nav->message);
        http_response_free(&response);
        if (page) {
            page->no_cache = nav->pending.no_replay;
            uint64_t before = nav->store->last_document;
            commit_response(nav, page, nav->pending.url, nav->pending.action, nav->pending.index);
            struct browser_profile *profile = nav->store->profile;
            if (!nav->pending.no_replay && profile && profile->config.save_history && !profile->private_mode &&
                before != nav->store->last_document) {
                const struct history_entry *entry = navigation_entry(nav);
                if (!record_change(profile, VISITS, RECORD_ADD, 0, entry->title, entry->final_url)) {
                    navigation_message(nav, "Unable to save browsing history", true);
                }
            }
        } else {
            nav->error = true;
        }
    } else if (result == HTTP_ATTACHMENT && !nav->pending.no_replay) {
        nav->offer = copy_string(response.url);
        nav->offer_meta = response.meta;
        size_t used = strlen(nav->message);
        snprintf(nav->message + used, sizeof(nav->message) - used, " | W to download");
        nav->error = false;
    } else if (result == HTTP_AUTH && (!nav->pending.no_replay || nav->pending.authentication)) {
        if (!response.https) {
            navigation_message(nav, "Basic authentication requires HTTPS", true);
        } else if (nav->auth_attempts >= 3) {
            navigation_message(nav, "Basic authentication retry limit reached", true);
        } else {
            nav->offer = copy_string(response.url);
            nav->offer_meta = response.meta;
            navigation_message(nav, "Basic authentication required | U to sign in", false);
        }
    } else {
        nav->error = true;
    }
    http_response_free(&response);
    clear_request(nav);
}

static void visit_local(struct navigation *nav, const char *url, enum navigation_action action,
                        size_t index)
{
    secure_free(nav->offer);
    nav->offer = NULL;
    nav->local.downloads = &nav->store->downloads;
    nav->local.information = nav->information;
    struct browser_page *page = nav->store->profile ?
        internal_build(url, nav->store->profile, &nav->local, nav->store->cache.count,
                       nav->store->cache.bytes) : home_page(nav->store->provider);
    if (page) {
        commit_response(nav, page, url, action, index);
    } else {
        navigation_message(nav, "Unable to build the local page", true);
    }
}

void navigation_info(struct navigation *nav)
{
    const struct history_entry *entry = navigation_entry(nav);
    if (!entry || !nav->page || nav->page->source) {
        navigation_message(nav, "Open a web page to view its response information", true);
        return;
    }
    if (!nav->information) nav->information = malloc(sizeof(*nav->information));
    struct page_information *info = nav->information;
    if (!info) {
        navigation_message(nav, "Unable to allocate page information", true);
        return;
    }
    memset(info, 0, sizeof(*info));
    info->valid = true;
    snprintf(info->title, sizeof(info->title), "%s", entry->no_replay ? "Private response" : entry->title);
    const char *urls[] = {entry->request_url, entry->final_url};
    char *dest[] = {info->requested, info->final};
    for (size_t i = 0; i < 2; ++i) {
        char *clean = profile_url(urls[i], true);
        if (clean) {
            snprintf(dest[i], URL_MAX_LENGTH + 1, "%.*s", (int)strcspn(clean, "?#"), clean);
            secure_free(clean);
        }
    }
    info->metadata = nav->page->meta;
    secure_clear(info->metadata.realm, sizeof(info->metadata.realm));
    secure_clear(info->metadata.disposition, sizeof(info->metadata.disposition));
    const struct rendered_page *document = &nav->page->document;
    for (size_t i = 0; i < document->link_count; ++i) {
        if (!document->links[i].action) ++info->links;
    }
    info->forms = document->forms ? document->forms->count : 0;
    navigation_local(nav, internal_address(INTERNAL_PAGEINFO));
}

bool navigation_is_home(const struct navigation *nav)
{
    const struct history_entry *entry = navigation_entry(nav);
    return entry && strcmp(entry->final_url, HOME_URL) == 0;
}

void navigation_local(struct navigation *nav, const char *url)
{
    if (nav->pending.request || !internal_route(url)) {
        return;
    }
    const struct history_entry *entry = navigation_entry(nav);
    if (entry && !strcmp(entry->final_url, url)) {
        return;
    }
    nav->local.offset = 0;
    nav->local.filter[0] = 0;
    visit_local(nav, url, NAV_OPEN, 0);
}

void navigation_refresh_local(struct navigation *nav)
{
    const struct history_entry *entry = navigation_entry(nav);
    if (entry && nav->page && nav->page->source) {
        visit_local(nav, entry->request_url, NAV_RELOAD, nav->current);
    }
}

void navigation_home(struct navigation *nav)
{
    const struct browser_profile *profile = nav->store->profile;
    const char *url = profile ? profile->config.homepage : HOME_URL;
    if (!strcmp(url, HOME_URL)) {
        navigation_local(nav, HOME_URL);
    } else {
        navigation_open_url(nav, url);
    }
}

void navigation_restore(struct navigation *nav)
{
    if (nav->needs_restore && !nav->pending.request) {
        const struct history_entry *entry = navigation_entry(nav);
        if (!entry || entry->no_replay) {
            nav->needs_restore = false;
            navigation_message(nav, "Request was not replayed | Return to the form to submit again", false);
        } else if (internal_route(entry->request_url)) {
            nav->needs_restore = false;
            visit_local(nav, entry->request_url, NAV_HISTORY, nav->current);
        } else if (!nav->store->loading_tab && !nav->store->downloads.request) {
            nav->needs_restore = false;
            start(nav, entry->request_url, NAV_HISTORY, nav->current);
        }
    }
}

void navigation_activate(struct navigation *nav, unsigned width)
{
    navigation_sync_cookies(nav->store);
    nav->active = true;
    nav->width = width;
    const struct history_entry *entry = navigation_entry(nav);
    struct browser_page *inactive = take_inactive_form(nav);
    if (inactive && inactive->cookie_epoch == cookies_generation() &&
        build_layout(nav, inactive, &nav->layout, width)) {
        nav->page = inactive;
    } else {
        page_free(inactive);
    }
    if (entry && !nav->page) {
        const struct browser_page *cached = cache_peek(&nav->store->cache, entry->document_id);
        if (cached && build_layout(nav, cached, &nav->layout, width)) {
            nav->page = cache_take(&nav->store->cache, entry->document_id);
        } else if (!cached) {
            nav->needs_restore = true;
            navigation_restore(nav);
        }
    }
    nav->changed = true;
    enforce_budget(nav);
}

void navigation_suspend(struct navigation *nav)
{
    if (nav->page) {
        const struct history_entry *entry = navigation_entry(nav);
        if (entry) suspend_current_page(nav, nav->page, entry->document_id);
        else page_free(nav->page);
        nav->page = NULL;
    }
    layout_free(&nav->layout);
    nav->store->active_bytes = 0;
    nav->active = false;
    nav->needs_restore = false;
}

void navigation_free(struct navigation *nav)
{
    clear_request(nav);
    secure_free(nav->offer);
    for (size_t index = 0; index < nav->count; ++index) {
        page_free(cache_take(&nav->store->cache, nav->history[index].document_id));
        entry_free(&nav->history[index]);
    }
    page_free(nav->page);
    page_free(take_inactive_form(nav));
    free(nav->information);
    free(nav->local.draft);
    layout_free(&nav->layout);
    if (nav->active) {
        nav->store->active_bytes = 0;
    }
}
