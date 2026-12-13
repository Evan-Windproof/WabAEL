#include "navigation.h"
#include "url.h"
#include "utils.h"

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
    free(entry->request_url);
    free(entry->final_url);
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
        page_free(cache_take(&nav->cache, id));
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
        if (history_references(nav, old_id)) {
            cache_put(&nav->cache, old_id, old);
        } else {
            page_free(old);
        }
    }
}

static bool build_layout(struct navigation *nav, const struct browser_page *page,
                         struct text_layout *layout, unsigned width)
{
    if (layout_reflow(layout, &page->document, width)) {
        return true;
    }
    layout_free(layout);
    navigation_message(nav, "unable to lay out page within resource limits", true);
    return false;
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
    return true;
}

static void start(struct navigation *nav, const char *url, enum navigation_action action,
                  size_t index)
{
    if (nav->pending.request) {
        return;
    }

    char *validated = NULL;
    /* Resolve an absolute URL against itself to require an explicit HTTP(S) scheme. */
    if (url_resolve(url, "", &validated) != URL_OK) {
        navigation_message(nav, "invalid HTTP or HTTPS target", true);
        return;
    }
    free(validated);
    char *copy = copy_string(url);
    if (!copy) {
        navigation_message(nav, "unable to allocate request URL", true);
        return;
    }
    struct http_request *request = http_start(copy, nav->message);
    if (!request) {
        free(copy);
        nav->error = true;
        return;
    }
    nav->pending = (struct pending_navigation){request, copy, action, index};
    navigation_message(nav, "", false);
}

static void jump_anchor(struct navigation *nav, const char *target, const char *fragment)
{
    struct reading_position position = {0};
    if (!rendered_anchor_offset(&nav->page->document, fragment, &position.offset)) {
        navigation_message(nav, "Anchor not found", true);
        return;
    }
    uint64_t id = navigation_entry(nav)->document_id;
    struct history_entry entry;
    if (!make_entry(&entry, target, target, nav->page, id, position)) {
        navigation_message(nav, "unable to allocate history entry", true);
        return;
    }

    append_history(nav, entry);
    nav->changed = true;
    navigation_message(nav, "", false);
}

void navigation_open_link(struct navigation *nav, size_t number)
{
    if (nav->pending.request) {
        return;
    }
    if (!nav->page || number == 0 || number > nav->page->document.link_count) {
        navigation_message(nav, "Link number not found", true);
        return;
    }

    const char *target = nav->page->document.links[number - 1].url;
    const char *fragment = strchr(target, '#');
    if (fragment && url_same_document(target, nav->page->url)) {
        jump_anchor(nav, target, fragment + 1);
    } else {
        start(nav, target, NAV_OPEN, 0);
    }
}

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
    uint64_t old_id = navigation_entry(nav)->document_id;
    if (target->document_id != old_id) {
        const struct browser_page *cached = cache_peek(&nav->cache, target->document_id);
        if (!cached) {
            start(nav, target->request_url, NAV_HISTORY, index);
            return;
        }
        struct text_layout layout = {0};
        if (!build_layout(nav, cached, &layout, nav->width)) {
            return;
        }
        struct browser_page *old = nav->page;
        nav->page = cache_take(&nav->cache, target->document_id);
        layout_free(&nav->layout);
        nav->layout = layout;
        retain_previous(nav, old, old_id);
    }

    nav->current = index;
    nav->changed = true;
    navigation_message(nav, "", false);
}

void navigation_reload(struct navigation *nav)
{
    const struct history_entry *entry = navigation_entry(nav);
    start(nav, entry ? entry->request_url : nav->initial_url, entry ? NAV_RELOAD : NAV_OPEN,
          nav->current);
}

static void clear_request(struct navigation *nav)
{
    http_request_free(nav->pending.request);
    free(nav->pending.url);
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

static void commit_response(struct navigation *nav, struct browser_page *page)
{
    struct text_layout layout = {0};
    char *effective = final_url(page->url, nav->pending.url);
    if (!effective || nav->last_id == UINT64_MAX) {
        navigation_message(nav, "unable to save final URL or history", true);
        free(effective);
        page_free(page);
        return;
    }
    if (!build_layout(nav, page, &layout, nav->width)) {
        free(effective);
        page_free(page);
        return;
    }

    enum navigation_action action = nav->pending.action;
    size_t index = nav->pending.index;
    struct reading_position pos = {0};
    bool missing_anchor = false;
    if (action != NAV_OPEN) {
        pos = nav->history[index].position;
        if (pos.offset > page->document.length) {
            pos.offset = page->document.length;
        }
        if (action == NAV_RELOAD && pos.link) {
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
    uint64_t id = nav->last_id + 1;
    if (!make_entry(&entry, nav->pending.url, effective, page, id, pos)) {
        navigation_message(nav, "unable to allocate history entry", true);
        layout_free(&layout);
        free(effective);
        page_free(page);
        return;
    }
    free(effective);

    uint64_t old_id = nav->count ? navigation_entry(nav)->document_id : 0;
    struct browser_page *old = nav->page;
    if (action == NAV_OPEN) {
        append_history(nav, entry);
    } else {
        replace_history(nav, index, entry);
    }
    nav->last_id = id;
    nav->page = page;
    layout_free(&nav->layout);
    nav->layout = layout;
    retain_previous(nav, old, old_id);
    nav->changed = true;
    navigation_message(nav, missing_anchor ? "Anchor not found" : "", missing_anchor);
}

void navigation_update(struct navigation *nav)
{
    struct http_response response = {0};
    enum http_result result = http_update(nav->pending.request, &response, nav->message);
    if (result == HTTP_PENDING) {
        return;
    }
    if (result == HTTP_DONE) {
        struct browser_page *page = page_create(&response, nav->message);
        http_response_free(&response);
        if (page) {
            commit_response(nav, page);
        } else {
            nav->error = true;
        }
    } else {
        nav->error = true;
    }
    clear_request(nav);
}

void navigation_free(struct navigation *nav)
{
    clear_request(nav);
    for (size_t index = 0; index < nav->count; ++index) {
        entry_free(&nav->history[index]);
    }
    page_free(nav->page);
    cache_clear(&nav->cache);
    layout_free(&nav->layout);
}
