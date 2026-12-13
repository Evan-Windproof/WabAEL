#define _POSIX_C_SOURCE 200809L
#include "profile.h"
#include "home.h"
#include "utils.h"
#include "cookies.h"

#include <curl/curl.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/random.h>

static const char *const files[] = {"bookmarks.tsv", "history.tsv", "session.tsv"};
static const char *const headers[] = {"WabAEL-bookmarks\t1", "WabAEL-history\t1", "WabAEL-session\t1"};

void profile_apply(struct browser_profile *profile, const struct browser_config *config)
{
    profile->config = *config;
    profile->provider = (struct search_provider){profile->config.provider, profile->config.search_url};
    if (profile->search_override) {
        search_set_provider(&profile->provider, profile->search_override);
    }
    if (profile->private_mode) {
        profile->config.save_history = false;
        profile->config.save_session = false;
        profile->config.restore_session = false;
    }
    http_configure_limits(config->connect_timeout, config->request_timeout, config->max_redirects);
    cookies_configure(!profile->no_cookies && !strcmp(config->cookies, "session"));
    ++profile->theme_revision;
}

bool profile_init(struct browser_profile *profile, const char *path, bool no_config, bool private_mode,
                  const char *search_override)
{
    *profile = (struct browser_profile){
        .private_mode = private_mode, .no_config = no_config, .search_override = search_override
    };
    if (path) {
        int n;
        if (path[0] == '/') {
            n = snprintf(profile->config_file, STORAGE_PATH, "%s", path);
        } else {
            char cwd[STORAGE_PATH];
            if (!getcwd(cwd, sizeof(cwd))) {
                return false;
            }
            n = snprintf(profile->config_file, STORAGE_PATH, "%s/%s", cwd, path);
        }
        if (n < 0 || n >= STORAGE_PATH) {
            return false;
        }
    } else {
        storage_path(profile->config_file, XDG_CONFIG, "config.ini");
    }
    storage_path(profile->keys_file, XDG_CONFIG, "keybindings.ini");
    for (int i = BOOKMARKS; i <= SESSION; ++i) {
        storage_path(profile->records_file[i], i == BOOKMARKS ? XDG_DATA : XDG_STATE, files[i]);
    }
    struct browser_config config;
    config_defaults(&config);
    if (!no_config && *profile->config_file && !config_load(&config, profile->config_file)) {
        fputs("wabael: some configuration values could not be loaded; valid values retained\n", stderr);
    }
    profile->saved_config = config;
    profile_apply(profile, &config);
    return true;
}

char *profile_url(const char *input, bool strip_credentials)
{
    char *url = NULL;
    if (url_resolve(input, "", &url) != URL_OK) {
        return NULL;
    }
    if (strchr(input, '#') && !strchr(url, '#') && strlen(input) <= URL_MAX_LENGTH) {
        free(url);
        url = copy_string(input);
        if (!url) {
            return NULL;
        }
    }
    CURLU *parsed = curl_url();
    if (!parsed || curl_url_set(parsed, CURLUPART_URL, url, 0) != CURLUE_OK) {
        curl_url_cleanup(parsed);
        free(url);
        return NULL;
    }
    char *user = NULL;
    char *password = NULL;
    CURLUcode u = curl_url_get(parsed, CURLUPART_USER, &user, 0);
    CURLUcode p = curl_url_get(parsed, CURLUPART_PASSWORD, &password, 0);
    bool credentials = u == CURLUE_OK || p == CURLUE_OK;
    curl_free(user);
    if (password) secure_clear(password, strlen(password));
    curl_free(password);
    if (credentials || u != CURLUE_NO_USER || p != CURLUE_NO_PASSWORD) {
        secure_free(url);
        url = NULL;
        char *clean = NULL;
        if (credentials && strip_credentials &&
            curl_url_set(parsed, CURLUPART_USER, NULL, 0) == CURLUE_OK &&
            curl_url_set(parsed, CURLUPART_PASSWORD, NULL, 0) == CURLUE_OK &&
            curl_url_get(parsed, CURLUPART_URL, &clean, 0) == CURLUE_OK) {
            url = copy_string(clean);
        }
        curl_free(clean);
    }
    curl_url_cleanup(parsed);
    return url;
}

static void free_record(struct local_record *item)
{
    free(item->url);
    free(item->title);
    free(item->group);
}

void records_free(struct local_records *records)
{
    for (size_t i = 0; i < records->count; ++i) {
        free_record(&records->items[i]);
    }
    free(records->items);
    *records = (struct local_records){0};
}

/* Decode in place only after splitting physical fields. */
static bool unescape(char *field, size_t limit)
{
    char *out = field;
    for (const char *read = field; *read; ++read) {
        unsigned char byte = (unsigned char)*read;
        if (byte == '\\') {
            switch (*++read) {
            case '\\': byte = '\\'; break;
            case 't': byte = '\t'; break;
            case 'n': byte = '\n'; break;
            case 'r': byte = '\r'; break;
            default: return false;
            }
        } else if (byte < 32 || byte == 127) {
            return false;
        }
        *out++ = (char)byte;
        if ((size_t)(out - field) > limit) {
            return false;
        }
    }
    *out = 0;
    return utf8_valid((const unsigned char *)field, (size_t)(out - field));
}

static bool number(const char *str, uint64_t *result)
{
    if (!*str || strspn(str, "0123456789") != strlen(str)) {
        return false;
    }
    errno = 0;
    unsigned long long n = strtoull(str, NULL, 10);
    if (errno) {
        return false;
    }
    *result = (uint64_t)n;
    return true;
}

static bool decode_record(char *line, enum record_kind kind, struct local_records *list)
{
    char *fields[5] = {line};
    for (size_t i = 1; i < 5; ++i) {
        char *tab = strchr(fields[i - 1], '\t');
        if (!tab) {
            return false;
        }
        *tab = 0;
        fields[i] = tab + 1;
    }
    struct local_record item = {0};
    if (!number(fields[0], &item.id) || !item.id || !number(fields[1], &item.time) ||
        item.time > UINT64_C(253402300799) || !unescape(fields[2], RECORD_TITLE) ||
        !unescape(fields[3], URL_MAX_LENGTH) || !unescape(fields[4], RECORD_CATEGORY)) {
        return false;
    }
    item.url = kind == SESSION && !strcmp(fields[3], HOME_URL)
        ? copy_string(HOME_URL) : profile_url(fields[3], false);
    if (!item.url || (kind == SESSION && strcmp(fields[4], "") && strcmp(fields[4], "active"))) {
        free_record(&item);
        return false;
    }
    for (size_t i = 0; i < list->count; ++i) {
        if (list->items[i].id == item.id ||
            (kind == BOOKMARKS && !strcmp(list->items[i].url, item.url))) {
            free_record(&item);
            return false;
        }
    }
    item.title = copy_string(fields[2]);
    item.group = copy_string(fields[4]);
    if (!item.title || !item.group) {
        free_record(&item);
        return false;
    }
    list->items[list->count++] = item;
    return true;
}

static bool decode(const char *data, size_t length, enum record_kind kind, struct local_records *list)
{
    if (!length) {
        return true;
    }
    const char *nl = memchr(data, '\n', length);
    if (!nl || (size_t)(nl - data) != strlen(headers[kind]) ||
        memcmp(data, headers[kind], strlen(headers[kind]))) {
        return false;
    }
    size_t maximum = kind == SESSION ? 16 : RECORD_LIMIT;
    list->items = calloc(maximum, sizeof(*list->items));
    if (!list->items) {
        return false;
    }
    char line[URL_MAX_LENGTH * 2 + 1024];
    size_t active = 0;
    const char *end = data + length;
    for (const char *row = nl + 1; row < end;) {
        nl = memchr(row, '\n', (size_t)(end - row));
        size_t n = nl ? (size_t)(nl - row) : 0;
        bool valid = nl && n < sizeof(line) && list->count < maximum;
        if (valid) {
            memcpy(line, row, n);
            line[n] = 0;
            errno = 0;
            valid = decode_record(line, kind, list);
            if (!valid && errno == ENOMEM) {
                records_free(list);
                return false;
            }
        }
        if (kind == SESSION) {
            if (!valid || list->items[list->count - 1].id != list->count) {
                records_free(list);
                return false;
            }
            active += !strcmp(list->items[list->count - 1].group, "active");
        }
        row = nl ? nl + 1 : end;
    }
    if (kind == SESSION && active != 1) {
        records_free(list);
        return false;
    }
    return true;
}

bool records_load(const struct browser_profile *profile, enum record_kind kind, struct local_records *out)
{
    *out = (struct local_records){0};
    if (profile->private_mode && kind != BOOKMARKS) {
        return true;
    }
    char *data = NULL;
    size_t length = 0;
    enum storage_result state = storage_read(profile->records_file[kind], DATA_BYTES, &data, &length);
    bool ok = state != STORAGE_ERROR && decode(data, length, kind, out);
    free(data);
    return ok;
}

static void escaped(FILE *out, const char *text)
{
    for (; *text; ++text) {
        switch (*text) {
        case '\\': fputs("\\\\", out); break;
        case '\t': fputs("\\t", out); break;
        case '\n': fputs("\\n", out); break;
        case '\r': fputs("\\r", out); break;
        default: fputc((unsigned char)*text, out); break;
        }
    }
}

static size_t row_bound(const struct local_record *item)
{
    return 64 + 2 * (strlen(item->url) + strlen(item->title) + strlen(item->group));
}

static bool encode(const struct local_records *list, enum record_kind kind, char **data, size_t *size)
{
    size_t bound = 64;
    for (size_t i = 0; i < list->count; ++i) {
        bound += row_bound(&list->items[i]);
    }
    size_t first = 0;
    while (kind == VISITS && bound > DATA_BYTES && first < list->count) {
        bound -= row_bound(&list->items[first++]);
    }
    if (bound > DATA_BYTES) {
        return false;
    }
    FILE *out = open_memstream(data, size);
    if (!out) {
        return false;
    }
    fprintf(out, "%s\n", headers[kind]);
    for (size_t i = first; i < list->count; ++i) {
        const struct local_record *r = &list->items[i];
        fprintf(out, "%" PRIu64 "\t%" PRIu64 "\t", r->id, r->time);
        escaped(out, r->title);
        fputc('\t', out);
        escaped(out, r->url);
        fputc('\t', out);
        escaped(out, r->group);
        fputc('\n', out);
    }
    bool ok = !ferror(out);
    return fclose(out) == 0 && ok;
}

static void remove_record(struct local_records *list, size_t index)
{
    free_record(&list->items[index]);
    --list->count;
    memmove(&list->items[index], &list->items[index + 1], (list->count - index) * sizeof(*list->items));
}

static char *clean_text(const char *text, size_t limit)
{
    const unsigned char *p = (const unsigned char *)text;
    const unsigned char *end = p + strlen(text);
    char safe[RECORD_TITLE + 1];
    size_t used = 0;
    while (p < end) {
        const unsigned char *character;
        size_t size = safe_character(&p, end, &character);
        if (size > limit - used) {
            break;
        }
        if (size && !(size == 1 && (*character == '\f' || *character == '\v'))) {
            memcpy(safe + used, character, size);
            used += size;
        }
    }
    safe[used] = 0;
    return copy_string(safe);
}

struct change {
    enum record_kind kind;
    enum record_field field;
    uint64_t id;
    const char *text;
    const char *url;
    size_t maximum;
};

static bool apply_record(struct local_records *list, const struct change *change)
{
    size_t index = list->count;
    for (size_t i = 0; i < list->count; ++i) {
        const struct local_record *item = &list->items[i];
        if (item->id == change->id || (change->kind == BOOKMARKS && change->field == RECORD_ADD &&
                                     !strcmp(item->url, change->url))) {
            index = i;
        }
        if (change->field == RECORD_URL && item->id != change->id && !strcmp(item->url, change->url)) {
            return false;
        }
    }
    if (change->field == RECORD_DELETE && index < list->count) {
        remove_record(list, index);
        return true;
    }
    if (index < list->count) {
        struct local_record *item = &list->items[index];
        char **field = change->field == RECORD_URL ? &item->url :
                       change->field == RECORD_GROUP ? &item->group : &item->title;
        const char *text = change->field == RECORD_URL ? change->url : change->text;
        char *copy = change->field == RECORD_URL ? copy_string(text) :
                     clean_text(text, change->field == RECORD_GROUP ? RECORD_CATEGORY : RECORD_TITLE);
        if (!copy) {
            return false;
        }
        free(*field);
        *field = copy;
        return true;
    }
    if (change->field != RECORD_ADD) {
        return false;
    }
    if (change->kind == VISITS) {
        while (list->count >= change->maximum) {
            remove_record(list, 0);
        }
    }
    if (list->count == RECORD_LIMIT) {
        return false;
    }
    if (!list->items) {
        list->items = calloc(RECORD_LIMIT, sizeof(*list->items));
        if (!list->items) {
            return false;
        }
    }
    uint64_t id = 0;
    for (unsigned attempt = 0; attempt < 8 && !id; ++attempt) {
        if (getrandom(&id, sizeof(id), 0) != sizeof(id)) {
            return false;
        }
        for (size_t i = 0; i < list->count; ++i) {
            if (list->items[i].id == id) {
                id = 0;
                break;
            }
        }
    }
    if (!id) {
        return false;
    }
    time_t now = time(NULL);
    struct local_record item = {id, now < 0 ? 0 : (uint64_t)now,
        clean_text(change->text, RECORD_TITLE), copy_string(change->url), copy_string("")};
    if (!item.title || !item.url || !item.group) {
        free_record(&item);
        return false;
    }
    list->items[list->count++] = item;
    return true;
}

static bool edit_records(const char *old, size_t length, char **data, size_t *size, void *context)
{
    const struct change *change = context;
    struct local_records list = {0};
    bool ok = decode(old, length, change->kind, &list) && apply_record(&list, change) &&
              encode(&list, change->kind, data, size);
    records_free(&list);
    return ok;
}

bool record_change(struct browser_profile *profile, enum record_kind kind, enum record_field field,
                   uint64_t id, const char *title, const char *url)
{
    if (profile->private_mode || kind == SESSION) {
        return false;
    }
    char *normalized = url ? profile_url(url, kind == VISITS) : NULL;
    if ((field == RECORD_ADD || field == RECORD_URL) && !normalized) {
        return false;
    }
    struct change change = {kind, field, id, title ? title : "", normalized,
                            (size_t)profile->config.history_limit};
    bool ok = storage_edit(profile->records_file[kind], DATA_BYTES, edit_records, &change);
    free(normalized);
    return ok;
}

static bool write_session(const char *old, size_t length, char **data, size_t *size, void *context)
{
    (void)old;
    (void)length;
    return encode(context, SESSION, data, size);
}

bool records_save_session(const struct browser_profile *profile, const struct local_records *records)
{
    return !profile->private_mode && !profile->session_cleared && profile->config.save_session &&
           records->count && storage_replace(profile->records_file[SESSION], DATA_BYTES, write_session,
                                          (void *)records);
}

bool records_clear(struct browser_profile *profile, enum record_kind kind)
{
    if (profile->private_mode || !storage_clear(profile->records_file[kind], DATA_BYTES)) {
        return false;
    }
    if (kind == SESSION) {
        profile->session_cleared = true;
    }
    return true;
}
