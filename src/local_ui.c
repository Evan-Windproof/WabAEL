#include "local_ui.h"
#include "utils.h"
#include "cookies.h"

#include <stdlib.h>
#include <string.h>

#define RECORD_PAGE_ROWS 32u
#define ADD_BOOKMARK_ACTION (LOCAL_DOWNLOAD_RETRY + 1u)

static bool trusted(const struct local_interaction *ui, const struct navigation *nav)
{
    return nav->page && nav->page->source == ui->source && ui->source != INTERNAL_NONE;
}

static void note(struct navigation *nav, const char *text, bool error)
{
    navigation_message(nav, text, error);
}

static void edit(struct local_interaction *ui, struct text_input *input, const char *prompt,
                 const char *value)
{
    ui->mode = LOCAL_EDITING;
    snprintf(ui->prompt, sizeof(ui->prompt), "%s", prompt);
    input_set(input, value);
}

static void confirm(struct local_interaction *ui, const char *prompt)
{
    ui->mode = LOCAL_CONFIRMING;
    snprintf(ui->prompt, sizeof(ui->prompt), "%s [y/N]", prompt);
}

static enum record_kind record_page(enum internal_page page)
{
    return page == INTERNAL_BOOKMARKS ? BOOKMARKS : VISITS;
}

static struct browser_config *draft(struct navigation *nav)
{
    if (!nav->local.draft) {
        nav->local.draft = malloc(sizeof(*nav->local.draft));
        if (nav->local.draft) {
            *nav->local.draft = nav->store->profile->config;
        }
    }
    return nav->local.draft;
}

static void refresh_note(struct navigation *nav, const char *message, bool error)
{
    navigation_refresh_local(nav);
    note(nav, message, error);
}

static void setting_action(struct navigation *nav, unsigned action)
{
    struct browser_profile *profile = nav->store->profile;
    struct browser_config *config = draft(nav);
    if (!config) {
        note(nav, "Unable to allocate settings draft", true);
        return;
    }
    switch (action) {
    case LOCAL_DEFAULTS:
        config_defaults(config);
        refresh_note(nav, "Defaults staged. Apply or Save to confirm", false);
        break;
    case LOCAL_CANCEL:
        free(nav->local.draft);
        nav->local.draft = NULL;
        nav->local.preview_theme = false;
        refresh_note(nav, "Unapplied changes discarded", false);
        break;
    case LOCAL_APPLY:
        profile_apply(profile, config);
        nav->local.preview_theme = false;
        refresh_note(nav, "Settings applied for this session", false);
        break;
    case LOCAL_SAVE:
        if (profile->private_mode) {
            note(nav, "Private mode: configuration is read-only", true);
        } else if (!config_save(config, &profile->saved_config, profile->config_file, false)) {
            note(nav, "Unable to save configuration", true);
        } else {
            profile->saved_config = *config;
            profile_apply(profile, config);
            nav->local.preview_theme = false;
            refresh_note(nav, "Settings saved", false);
        }
        break;
    }
}

bool local_select(struct local_interaction *ui, struct navigation *nav, size_t number,
                  struct text_input *input)
{
    if (!nav->page || !nav->page->source || !number || number > nav->page->document.link_count) {
        return false;
    }
    const struct render_link *link = &nav->page->document.links[number - 1];
    if (!link->action) {
        return false;
    }

    ui->source = nav->page->source;
    ui->action = link->action;
    ui->value = link->value;
    if (ui->action == LOCAL_GO) {
        navigation_local(nav, internal_address((enum internal_page)ui->value));
    } else if (ui->action == LOCAL_SETTING) {
        struct browser_config *config = draft(nav);
        if (config && ui->value < CFG_COUNT) {
            char value[URL_MAX_LENGTH + 1];
            config_get(config, (enum config_key)ui->value, value);
            if (!strcmp(value, "true") || !strcmp(value, "false")) {
                config_set(config, (enum config_key)ui->value, !strcmp(value, "true") ? "false" : "true");
                refresh_note(nav, "Setting staged", false);
            } else {
                edit(ui, input, config_options[ui->value].label, value);
            }
        } else {
            note(nav, "Unable to edit settings", true);
        }
    } else if (ui->action >= LOCAL_APPLY && ui->action <= LOCAL_DEFAULTS) {
        setting_action(nav, ui->action);
    } else if (ui->action == LOCAL_FILTER) {
        edit(ui, input, "Search records", nav->local.filter);
    } else if (ui->action == LOCAL_SORT || ui->action == LOCAL_NEXT || ui->action == LOCAL_PREVIOUS) {
        if (ui->action == LOCAL_SORT) {
            nav->local.sort_title = !nav->local.sort_title;
            nav->local.offset = 0;
        } else if (ui->action == LOCAL_NEXT) {
            nav->local.offset += RECORD_PAGE_ROWS;
        } else if (nav->local.offset >= RECORD_PAGE_ROWS) {
            nav->local.offset -= RECORD_PAGE_ROWS;
        }
        navigation_position(nav)->offset = 0;
        navigation_refresh_local(nav);
    } else if (ui->action == LOCAL_COOKIES) {
        confirm(ui, "Clear session cookies? This may sign you out.");
    } else if (ui->action == LOCAL_DOWNLOAD_CANCEL) {
        confirm(ui, "Cancel the active download?");
    } else if (ui->action == LOCAL_DOWNLOAD_CLEAR) {
        confirm(ui, "Clear finished task records?");
    } else if (ui->action == LOCAL_CACHE) {
        confirm(ui, "Clear memory cache?");
    } else if (nav->store->profile->private_mode) {
        note(nav, "Private mode: local data is read-only", true);
    } else if (ui->action == LOCAL_EDIT_KEY) {
        edit(ui, input, "Keybinding (action = Key, Key)", "");
    } else if (ui->action == LOCAL_DELETE) {
        confirm(ui, "Delete this record?");
    } else if (ui->action == LOCAL_CLEAR) {
        confirm(ui, ui->value == BOOKMARKS ? "Delete all bookmarks?" :
                 ui->value == SESSION ? "Clear saved session?" : "Clear persistent history?");
    } else if (ui->action == LOCAL_RESET_CONFIG || ui->action == LOCAL_RESET_KEYS) {
        confirm(ui, ui->action == LOCAL_RESET_CONFIG ? "Restore default configuration?" :
                                                     "Restore default keybindings?");
    } else if (ui->action == LOCAL_TITLE || ui->action == LOCAL_URL || ui->action == LOCAL_CATEGORY) {
        struct local_records records;
        bool found = false;
        if (records_load(nav->store->profile, BOOKMARKS, &records)) {
            for (size_t i = 0; i < records.count; ++i) {
                struct local_record *record = &records.items[i];
                if (record->id == ui->value) {
                    edit(ui, input, ui->action == LOCAL_TITLE ? "Bookmark title" :
                         ui->action == LOCAL_URL ? "Bookmark URL" : "Bookmark category",
                         ui->action == LOCAL_TITLE ? record->title :
                         ui->action == LOCAL_URL ? record->url : record->group);
                    found = true;
                    break;
                }
            }
        }
        records_free(&records);
        if (!found) {
            note(nav, "Bookmark is unavailable", true);
        }
    }
    return true;
}

void local_bookmark(struct local_interaction *ui, struct navigation *nav, struct text_input *input)
{
    if (nav->store->profile->private_mode || !nav->page || nav->page->source) {
        note(nav, nav->store->profile->private_mode ? "Private mode: bookmarks are read-only" :
                                                    "Open a web page before bookmarking", true);
        return;
    }
    const struct history_entry *entry = navigation_entry(nav);
    if (entry->no_replay) {
        note(nav, "This response is excluded from bookmarks", true);
        return;
    }
    char *url = profile_url(entry->final_url, false);
    if (!url) {
        note(nav, "Bookmark URL is invalid or contains credentials", true);
        return;
    }
    snprintf(ui->bookmark_url, sizeof(ui->bookmark_url), "%s", url);
    free(url);
    snprintf(ui->bookmark_title, sizeof(ui->bookmark_title), "%s", entry->title);
    struct local_records records;
    if (records_load(nav->store->profile, BOOKMARKS, &records)) {
        for (size_t i = 0; i < records.count; ++i) {
            if (!strcmp(records.items[i].url, ui->bookmark_url)) {
                snprintf(ui->bookmark_title, sizeof(ui->bookmark_title), "%s", records.items[i].title);
                break;
            }
        }
    }
    records_free(&records);
    navigation_local(nav, internal_address(INTERNAL_BOOKMARKS));
    if (nav->page && nav->page->source == INTERNAL_BOOKMARKS) {
        ui->source = INTERNAL_BOOKMARKS;
        ui->action = ADD_BOOKMARK_ACTION;
        edit(ui, input, "Bookmark title", ui->bookmark_title[0] ? ui->bookmark_title : ui->bookmark_url);
    }
}

void local_submit(struct local_interaction *ui, struct navigation *nav, const char *text,
                  struct key_bindings *bindings)
{
    ui->mode = LOCAL_IDLE;
    if (!trusted(ui, nav)) {
        return;
    }
    struct browser_profile *profile = nav->store->profile;
    bool ok = false;
    const char *success = "Local data updated";
    switch (ui->action) {
    case LOCAL_SETTING:
        if (nav->local.draft && config_set(nav->local.draft, (enum config_key)ui->value, text)) {
            if (ui->value >= CFG_THEME && ui->value <= CFG_MATCH) {
                nav->local.preview_theme = true;
            }
            refresh_note(nav, "Setting staged", false);
        } else {
            note(nav, "Invalid setting value", true);
        }
        return;
    case LOCAL_FILTER:
        if (strlen(text) >= sizeof(nav->local.filter)) {
            note(nav, "Filter exceeds the local search limit", true);
            return;
        }
        strcpy(nav->local.filter, text);
        nav->local.offset = 0;
        navigation_position(nav)->offset = 0;
        navigation_refresh_local(nav);
        return;
    case LOCAL_COOKIES: {
        bool ok = cookies_clear();
        navigation_sync_cookies(nav->store);
        refresh_note(nav, ok ? "Session cookies cleared" : "Unable to clear session cookies", !ok);
        return;
    }
    case LOCAL_DOWNLOAD_CANCEL:
        if (!nav->store->downloads.request) {
            refresh_note(nav, "No active download", false);
            return;
        }
        download_cancel(&nav->store->downloads);
        refresh_note(nav, "Download cancelled", false);
        return;
    case LOCAL_DOWNLOAD_CLEAR:
        download_clear(&nav->store->downloads);
        refresh_note(nav, "Finished task records cleared", false);
        return;
    case LOCAL_CACHE:
        cache_clear(&nav->store->cache);
        refresh_note(nav, "Memory cache cleared", false);
        return;
    default:
        break;
    }
    if (profile->private_mode) {
        note(nav, "Private mode: local data is read-only", true);
        return;
    }
    switch (ui->action) {
    case ADD_BOOKMARK_ACTION:
        ok = record_change(profile, BOOKMARKS, RECORD_ADD, 0,
                           *text ? text : ui->bookmark_title[0] ? ui->bookmark_title : ui->bookmark_url,
                           ui->bookmark_url);
        success = "Bookmark saved";
        break;
    case LOCAL_TITLE:
    case LOCAL_URL:
    case LOCAL_CATEGORY:
        ok = record_change(profile, BOOKMARKS, ui->action == LOCAL_TITLE ? RECORD_NAME :
                           ui->action == LOCAL_URL ? RECORD_URL : RECORD_GROUP,
                           ui->value, text, ui->action == LOCAL_URL ? text : NULL);
        break;
    case LOCAL_DELETE:
        ok = record_change(profile, record_page(ui->source), RECORD_DELETE, ui->value, NULL, NULL);
        nav->local.offset = 0;
        break;
    case LOCAL_CLEAR:
        ok = records_clear(profile, (enum record_kind)ui->value);
        nav->local.offset = 0;
        break;
    case LOCAL_RESET_CONFIG: {
        struct browser_config defaults;
        config_defaults(&defaults);
        ok = config_save(&defaults, &profile->saved_config, profile->config_file, true);
        if (ok) {
            profile->saved_config = defaults;
            profile_apply(profile, &defaults);
            free(nav->local.draft);
            nav->local.draft = NULL;
            nav->local.preview_theme = false;
        }
        break;
    }
    case LOCAL_EDIT_KEY:
        ok = bindings_save(bindings, profile->keys_file, text);
        if (!ok) {
            note(nav, "Invalid, conflicting, or unwritable keybinding", true);
            return;
        }
        break;
    case LOCAL_RESET_KEYS:
        ok = storage_clear(profile->keys_file, CONFIG_BYTES);
        if (ok) {
            *bindings = (struct key_bindings){0};
        }
        break;
    default: return;
    }
    refresh_note(nav, ok ? success : "Unable to update local data", !ok);
}
