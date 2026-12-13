#include "internal.h"
#include "home.h"
#include "page.h"
#include "utils.h"
#include "cookies.h"

#include <curl/curl.h>
#include <curses.h>
#include <inttypes.h>
#include <libxml/parser.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LIST_ROWS 32u

static const char *const addresses[] = {
    "", HOME_URL, "wabael://settings", "wabael://bookmarks", "wabael://history", "wabael://about",
    "wabael://data", "wabael://downloads", "wabael://pageinfo"
};
static const char *const titles[] = {
    "", "Home", "WabAEL Settings", "Bookmarks", "Browsing history", "About WabAEL",
    "Browsing data", "WabAEL Downloads", "Page information", "Unknown internal page"
};

enum internal_page internal_route(const char *url)
{
    if (!url || strncmp(url, "wabael://", 9)) {
        return INTERNAL_NONE;
    }
    for (int i = INTERNAL_HOME; i <= INTERNAL_PAGEINFO; ++i) {
        if (!strcmp(url, addresses[i])) {
            return (enum internal_page)i;
        }
    }
    return INTERNAL_UNKNOWN;
}

const char *internal_address(enum internal_page page)
{
    return page <= INTERNAL_PAGEINFO ? addresses[page] : "wabael://unknown";
}

struct local_builder {
    struct rendered_page *document;
    bool ok;
};

static void line(struct local_builder *builder, const char *format, ...)
{
    char text[STORAGE_PATH + 256];
    va_list args;
    va_start(args, format);
    int n = vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    if (builder->ok) {
        builder->ok = n >= 0 && (size_t)n < sizeof(text) &&
                      render_plain(NULL, builder->document, text, (size_t)n);
    }
}

static void action(struct local_builder *builder, const char *label, enum local_action key,
                   uint64_t value, const char *url)
{
    if (builder->ok) {
        builder->ok = render_local_link(builder->document, label, url ? url : "", key, value);
    }
}

static void settings(struct local_builder *builder, const struct browser_profile *profile,
                     const struct local_view *view)
{
    const struct browser_config *config = view->draft ? view->draft : &profile->config;
    if (profile->private_mode) {
        line(builder, "Private mode. Changes can be applied for this run only.\n");
    }
    const char *section = "";
    for (int i = 0; i < CFG_COUNT; ++i) {
        const struct config_option *item = &config_options[i];
        char value[URL_MAX_LENGTH + 1], label[URL_MAX_LENGTH + 128];
        if (strcmp(section, item->section)) {
            section = item->section;
            line(builder, "\n[%s]\n", section);
        }
        config_get(config, (enum config_key)i, value);
        snprintf(label, sizeof(label), "%s = %s", item->label, value);
        action(builder, label, LOCAL_SETTING, (uint64_t)i, NULL);
    }
    line(builder, "\n");
    action(builder, "Apply", LOCAL_APPLY, 0, NULL);
    action(builder, "Save", LOCAL_SAVE, 0, NULL);
    action(builder, "Cancel", LOCAL_CANCEL, 0, NULL);
    action(builder, "Stage default settings", LOCAL_DEFAULTS, 0, NULL);
    action(builder, "Edit keybinding", LOCAL_EDIT_KEY, 0, NULL);
    action(builder, "Restore default keybindings", LOCAL_RESET_KEYS, 0, NULL);
    action(builder, "Manage browsing data", LOCAL_GO, INTERNAL_DATA, NULL);
}

static bool contains(const char *text, const char *needle)
{
    size_t n = strlen(needle);
    size_t length = strlen(text);
    if (!n) {
        return true;
    }
    for (size_t i = 0; i + n <= length; ++i) {
        if (ascii_equal(text + i, needle, n)) {
            return true;
        }
    }
    return false;
}

static int title_order(const void *left, const void *right)
{
    const struct local_record *a = left, *b = right;
    return strcmp(a->title, b->title);
}

static int newest_first(const void *left, const void *right)
{
    const struct local_record *a = left, *b = right;
    if (a->time != b->time) {
        return a->time > b->time ? -1 : 1;
    }
    return a->id > b->id ? -1 : a->id != b->id;
}

static void listing(struct local_builder *builder, const struct browser_profile *profile,
                    const struct local_view *view, enum record_kind kind)
{
    action(builder, "Search records", LOCAL_FILTER, 0, NULL);
    if (kind == BOOKMARKS) {
        action(builder, view->sort_title ? "Sort by newest" : "Sort by title", LOCAL_SORT, 0, NULL);
    } else {
        line(builder, "Persistent history recording: %s\n", profile->config.save_history ? "on" : "off");
        action(builder, "Clear all history", LOCAL_CLEAR, VISITS, NULL);
    }
    line(builder, "Filter: %s\n\n", view->filter[0] ? view->filter : "(all)");
    struct local_records records;
    if (!records_load(profile, kind, &records)) {
        line(builder, "Unable to read local records.\n");
        records_free(&records);
        return;
    }
    if (records.count) {
        qsort(records.items, records.count, sizeof(*records.items),
              view->sort_title && kind == BOOKMARKS ? title_order : newest_first);
    }
    size_t matched = 0;
    for (size_t i = 0; i < records.count; ++i) {
        const struct local_record *r = &records.items[i];
        if (!contains(r->title, view->filter) && !contains(r->url, view->filter) &&
            !contains(r->group, view->filter)) {
            continue;
        }
        size_t position = matched++;
        if (position < view->offset || position - view->offset >= LIST_ROWS) {
            continue;
        }
        action(builder, *r->title ? r->title : r->url, LOCAL_NONE, 0, r->url);
        line(builder, "  %s%s%s  |  Unix time %" PRIu64 "\n", r->group,
             *r->group ? " | " : "", strlen(r->url) < STORAGE_PATH ? r->url : "(long URL)", r->time);
        if (kind == BOOKMARKS) {
            action(builder, "  Edit title", LOCAL_TITLE, r->id, NULL);
            action(builder, "  Edit URL", LOCAL_URL, r->id, NULL);
            action(builder, "  Edit category", LOCAL_CATEGORY, r->id, NULL);
        }
        action(builder, "  Delete", LOCAL_DELETE, r->id, NULL);
        line(builder, "\n");
    }
    line(builder, "%zu matching records\n", matched);
    if (view->offset) {
        action(builder, "Previous records", LOCAL_PREVIOUS, 0, NULL);
    }
    if (matched > view->offset + LIST_ROWS) {
        action(builder, "Next records", LOCAL_NEXT, 0, NULL);
    }
    records_free(&records);
}

static void data_page(struct local_builder *builder, const struct browser_profile *profile,
                      size_t count, size_t bytes)
{
    const char *paths[] = {profile->config_file, profile->keys_file, profile->records_file[BOOKMARKS],
                           profile->records_file[VISITS], profile->records_file[SESSION]};
    for (size_t i = 0; i < sizeof(paths) / sizeof(*paths); ++i) {
        long long size = *paths[i] ? storage_size(paths[i]) : -1;
        if (size >= 0) {
            line(builder, "%s (%lld bytes)\n", paths[i], size);
        } else {
            line(builder, "%s (unavailable)\n", paths[i]);
        }
    }
    line(builder, "\nMemory cache: %zu documents, %zu bytes\n\n", count, bytes);
    line(builder, "Cookies: %s (%zu in memory)\n\n",
         cookies_available() ? "session" : "disabled", cookies_count());
    action(builder, "Clear persistent history", LOCAL_CLEAR, VISITS, NULL);
    action(builder, "Clear saved session", LOCAL_CLEAR, SESSION, NULL);
    action(builder, "Clear memory cache", LOCAL_CACHE, 0, NULL);
    action(builder, "Delete all bookmarks", LOCAL_CLEAR, BOOKMARKS, NULL);
    action(builder, "Restore default configuration", LOCAL_RESET_CONFIG, 0, NULL);
    action(builder, "Restore default keybindings", LOCAL_RESET_KEYS, 0, NULL);
    action(builder, "Clear session cookies", LOCAL_COOKIES, 0, NULL);
}

static void show_downloads(struct local_builder *builder, const struct downloads *downloads)
{
    if (!downloads || !downloads->count) {
        line(builder, "No downloads in this session.\n");
        return;
    }
    if (downloads->request) action(builder, "Cancel download", LOCAL_DOWNLOAD_CANCEL, 0, NULL);
    action(builder, "Clear finished task records", LOCAL_DOWNLOAD_CLEAR, 0, NULL);
    static const char *const states[] = {"Downloading", "Completed", "Failed", "Cancelled"};
    for (size_t i = 0; i < downloads->count; ++i) {
        const struct download_task *task = &downloads->tasks[i];
        line(builder, "\n%s | %" PRIu64 " bytes", states[task->status], task->bytes);
        if (task->expected) {
            line(builder, " / %" PRIu64 " (%" PRIu64 "%%)", task->expected,
                 task->bytes > task->expected ? UINT64_C(100) : task->bytes * 100 / task->expected);
        }
        if (task->seconds > 0.01) {
            double rate = (double)task->bytes / task->seconds;
            line(builder, " | %.1f MiB/s", rate / (1024.0 * 1024.0));
            if (task->status == DOWNLOAD_ACTIVE && rate > 0 && task->expected > task->bytes)
                line(builder, " | %.0f s remaining", (double)(task->expected - task->bytes) / rate);
        }
        line(builder, "\n%s\n", task->path);
        if (*task->error) line(builder, "%s\n", task->error);
        if (task->retryable && (task->status == DOWNLOAD_FAILED || task->status == DOWNLOAD_CANCELLED))
            action(builder, "Retry download", LOCAL_DOWNLOAD_RETRY, i, NULL);
    }
}

static void show_information(struct local_builder *builder, const struct page_information *info)
{
    if (!info || !info->valid) {
        line(builder, "Press i on a loaded web page to view its response information.\n");
        return;
    }
    const struct http_metadata *meta = &info->metadata;
    line(builder, "%s\n", info->title);
    line(builder, "Request URL: %.3800s\n", info->requested);
    line(builder, "Final URL: %.3800s\n", info->final);
    line(builder, "HTTP status: %ld\n", meta->status);
    line(builder, "Content-Type: %s\nBody: %" PRIu64 " bytes\nRedirects: %u\n"
         "TLS: %s\nRequest time: %.3f s\nLinks: %zu\nForms: %zu\n",
         *meta->mime ? meta->mime : "(unspecified)", meta->bytes, meta->redirects,
         meta->https ? "Server certificate verified" : "HTTP connection", meta->seconds,
         info->links, info->forms);
    size_t length = strlen(meta->declared_length);
    if (length && strspn(meta->declared_length, "0123456789") == length)
        line(builder, "Content-Length: %s\n", meta->declared_length);
}

struct browser_page *internal_build(const char *url, const struct browser_profile *profile,
                                    const struct local_view *view, size_t count, size_t bytes)
{
    enum internal_page kind = internal_route(url);
    if (kind == INTERNAL_NONE) {
        return NULL;
    }
    if (kind == INTERNAL_HOME) {
        struct browser_page *home = home_page(&profile->provider);
        if (home) {
            struct local_builder builder = {&home->document, true};
            line(&builder, "\n");
            action(&builder, "Settings", LOCAL_GO, INTERNAL_SETTINGS, NULL);
            action(&builder, "Bookmarks", LOCAL_GO, INTERNAL_BOOKMARKS, NULL);
            action(&builder, "Browsing history", LOCAL_GO, INTERNAL_HISTORY, NULL);
            action(&builder, "About WabAEL", LOCAL_GO, INTERNAL_ABOUT, NULL);
            action(&builder, "Browsing data", LOCAL_GO, INTERNAL_DATA, NULL);
            if (!builder.ok) {
                page_free(home);
                return NULL;
            }
        }
        return home;
    }
    struct browser_page *page = calloc(1, sizeof(*page));
    if (!page) {
        return NULL;
    }
    page->url = copy_string(url);
    page->source = kind;
    snprintf(page->document.title, sizeof(page->document.title), "%s", titles[kind]);
    struct local_builder builder = {&page->document, page->url != NULL};
    line(&builder, "%s\n\n", titles[kind]);
    switch (kind) {
    case INTERNAL_SETTINGS: settings(&builder, profile, view); break;
    case INTERNAL_BOOKMARKS: listing(&builder, profile, view, BOOKMARKS); break;
    case INTERNAL_HISTORY: listing(&builder, profile, view, VISITS); break;
    case INTERNAL_DATA: data_page(&builder, profile, count, bytes); break;
    case INTERNAL_DOWNLOADS: show_downloads(&builder, view->downloads); break;
    case INTERNAL_PAGEINFO: show_information(&builder, view->information); break;
    case INTERNAL_ABOUT:
        line(&builder, "WabAEL %s\nThe Web, in its purest form.\n\n"
             "A lightweight terminal browser. Wab comes from Web, and AEL comes from "
             "the first three letters of Aelthoren.\n"
             "GPL-3.0 | Phase 7 development | Mode: %s\n"
             "Linked libcurl: %s | Linked libxml2: %s | ncursesw headers: %s\n",
             WABAEL_VERSION, profile->private_mode ? "Private" : "Normal",
             curl_version_info(CURLVERSION_NOW)->version, xmlParserVersion, NCURSES_VERSION);
        action(&builder, "GitHub repository", LOCAL_NONE, 0, "https://github.com/Evan-Windproof/WabAEL");
        break;
    case INTERNAL_UNKNOWN: line(&builder, "This internal address is unavailable.\n"); break;
    default: break;
    }
    if (!builder.ok) {
        page_free(page);
        return NULL;
    }
    return page;
}
