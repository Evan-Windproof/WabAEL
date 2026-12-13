#define _POSIX_C_SOURCE 200809L
#include "downloads.h"
#include "cookies.h"
#include "profile.h"
#include "utils.h"

#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

static bool filename(const char *name)
{
    size_t length = strlen(name);
    if (!length || length > 200 || name[0] == '.' || strpbrk(name, "/\\") ||
        !utf8_valid((const unsigned char *)name, length)) return false;
    const unsigned char *input = (const unsigned char *)name, *end = input + length;
    while (input < end) {
        const unsigned char *printable;
        const unsigned char *start = input;
        size_t bytes = safe_character(&input, end, &printable);
        if (!bytes || printable != start || bytes != (size_t)(input - start) ||
            (*start < 0x20 || *start == 0x7f)) return false;
    }
    return true;
}

static bool unescape(const char *raw, char name[201])
{
    int length = 0;
    char *decoded = curl_easy_unescape(NULL, raw, 0, &length);
    bool ok = decoded && length > 0 && length <= 200 && (size_t)length == strlen(decoded) &&
              filename(decoded);
    if (ok) memcpy(name, decoded, (size_t)length + 1);
    curl_free(decoded);
    return ok;
}

static bool header_name(const char *header, char name[201])
{
    char fallback[201] = "";
    const char *p = strchr(header, ';');
    while (p && *p) {
        ++p;
        while (*p == ' ' || *p == '\t') ++p;
        size_t key = strcspn(p, "=; \t");
        const char *value = p + key;
        while (*value == ' ' || *value == '\t') ++value;
        if (*value != '=') {
            p = strchr(value, ';');
            continue;
        }
        ++value;
        while (*value == ' ' || *value == '\t') ++value;
        bool quoted = *value == '"';
        if (quoted) ++value;
        char result[1024];
        size_t length = 0;
        while (*value && (quoted ? *value != '"' : *value != ';') && length + 1 < sizeof(result)) {
            if (quoted && *value == '\\' && value[1]) {
                /* Retain the separator so a Windows path is rejected. */
                result[length++] = *value++;
                if (length + 1 == sizeof(result)) break;
            }
            result[length++] = *value++;
        }
        bool complete = quoted ? *value == '"' : !*value || *value == ';';
        if (!quoted) while (length && text_space((unsigned char)result[length - 1])) --length;
        result[length] = 0;
        if (complete && key == 9 && !strncasecmp(p, "filename*", 9)) {
            const char *language = strchr(result, '\'');
            const char *encoded = language ? strchr(language + 1, '\'') : NULL;
            if (language == result + 5 && !strncasecmp(result, "UTF-8", 5) &&
                encoded && unescape(encoded + 1, name)) return true;
        } else if (complete && key == 8 && !strncasecmp(p, "filename", 8) && filename(result)) {
            strcpy(fallback, result);
        }
        p = strchr(value, ';');
    }
    if (!*fallback) return false;
    strcpy(name, fallback);
    return true;
}

static bool directory_setting(const struct browser_config *config, char directory[STORAGE_PATH])
{
    const char *path = config->download_directory;
    const char *home = getenv("HOME");
    if (strcmp(path, "auto")) {
        int n = snprintf(directory, STORAGE_PATH, "%s", path);
        return n > 0 && n < STORAGE_PATH;
    }
    if (!home || *home != '/') return false;
    const char *xdg = getenv("XDG_CONFIG_HOME");
    char settings[STORAGE_PATH];
    int n = xdg && *xdg == '/' ?
        snprintf(settings, sizeof(settings), "%s/user-dirs.dirs", xdg) :
        snprintf(settings, sizeof(settings), "%s/.config/user-dirs.dirs", home);
    char *data = NULL;
    size_t length;
    if (n > 0 && n < STORAGE_PATH && storage_read(settings, 16384, &data, &length) == STORAGE_OK) {
        char *state = NULL;
        for (char *line = strtok_r(data, "\n", &state); line; line = strtok_r(NULL, "\n", &state)) {
            line = ini_trim(line);
            static const char key[] = "XDG_DOWNLOAD_DIR=\"";
            if (strncmp(line, key, sizeof(key) - 1)) continue;
            char *value = line + sizeof(key) - 1;
            char *end = strrchr(value, '"');
            if (!end || end[1]) continue;
            *end = 0;
            n = !strncmp(value, "$HOME/", 6) ? snprintf(directory, STORAGE_PATH, "%s/%s", home, value + 6) :
                *value == '/' ? snprintf(directory, STORAGE_PATH, "%s", value) : -1;
            if (n > 0 && n < STORAGE_PATH && !strpbrk(directory, "$\\`")) {
                free(data);
                return true;
            }
        }
    }
    free(data);
    n = snprintf(directory, STORAGE_PATH, "%s/Downloads", home);
    return n > 0 && n < STORAGE_PATH;
}

bool download_path(const struct browser_config *config, const char *url, const char *disposition,
                   char path[STORAGE_PATH])
{
    char directory[STORAGE_PATH];
    if (!directory_setting(config, directory)) return false;
    char name[201] = "download";
    if (!header_name(disposition, name)) {
        CURLU *parsed = curl_url();
        char *segment = NULL;
        if (parsed && curl_url_set(parsed, CURLUPART_URL, url, 0) == CURLUE_OK &&
            curl_url_get(parsed, CURLUPART_PATH, &segment, 0) == CURLUE_OK) {
            const char *last = strrchr(segment, '/');
            unescape(last ? last + 1 : segment, name);
        }
        curl_free(segment);
        curl_url_cleanup(parsed);
    }
    int n = snprintf(path, STORAGE_PATH, "%s%s%s", directory,
                     directory[strlen(directory) - 1] == '/' ? "" : "/", name);
    return n > 0 && n < STORAGE_PATH;
}

static void record_free(struct download_task *task)
{
    secure_free(task->url);
    free(task->path);
}

static void finish(struct downloads *downloads, enum download_status status, const char *error)
{
    struct download_task *task = &downloads->tasks[0];
    if (downloads->request) http_request_free(downloads->request);
    downloads->request = NULL;
    if (downloads->file >= 0) close(downloads->file);
    if (*downloads->temporary) unlinkat(downloads->directory, downloads->temporary, 0);
    if (status == DOWNLOAD_COMPLETE) (void)fsync(downloads->directory);
    close(downloads->directory);
    downloads->directory = downloads->file = -1;
    downloads->temporary[0] = 0;
    task->status = status;
    task->retryable = task->retryable && !cookies_count();
    if (!task->retryable || status == DOWNLOAD_COMPLETE) {
        secure_free(task->url);
        task->url = NULL;
    }
    if (error && error != task->error) snprintf(task->error, sizeof(task->error), "%s", error);
}

static bool sink(void *context, const void *bytes, size_t length)
{
    struct downloads *downloads = context;
    struct download_task *task = &downloads->tasks[0];
    task->expected = http_expected(downloads->request);
    if (length > downloads->limit - task->bytes || task->expected > downloads->limit) {
        snprintf(task->error, sizeof(task->error), "Download exceeds size limit");
        return false;
    }
    const char *data = bytes;
    while (length) {
        ssize_t written = write(downloads->file, data, length);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            snprintf(task->error, sizeof(task->error), "Unable to write download: %s", strerror(errno));
            return false;
        }
        task->bytes += (size_t)written;
        data += written;
        length -= (size_t)written;
    }
    return true;
}

bool download_start(struct downloads *downloads, const struct browser_config *config,
                    const char *url, const char *path, char error[HTTP_ERROR_SIZE])
{
    if (downloads->request) {
        snprintf(error, HTTP_ERROR_SIZE, "A download is already running");
        return false;
    }
    const char *name = strrchr(path, '/');
    char *clean = profile_url(url, false);
    char *destination = copy_string(path);
    if (!name || !filename(name + 1) || !clean || !destination ||
        !utf8_valid((const unsigned char *)path, strlen(path))) {
        secure_free(clean);
        free(destination);
        snprintf(error, HTTP_ERROR_SIZE, "Invalid download URL or filename");
        return false;
    }
    char leaf[STORAGE_PATH];
    int parent = storage_open_parent(path, leaf, true);
    struct stat st;
    bool owned = parent >= 0 && fstat(parent, &st) == 0 && st.st_uid == geteuid() &&
                 !(st.st_mode & 0022);
    if (!owned || fstatat(parent, leaf, &st, AT_SYMLINK_NOFOLLOW) == 0 || errno != ENOENT) {
        if (parent >= 0) close(parent);
        secure_free(clean);
        free(destination);
        snprintf(error, HTTP_ERROR_SIZE, "%s", owned ? "Destination exists or is inaccessible; choose a new filename" :
                 "Download requires a writable user-owned directory without symbolic links");
        return false;
    }
    if (downloads->count == DOWNLOAD_TASK_LIMIT) record_free(&downloads->tasks[--downloads->count]);
    memmove(&downloads->tasks[1], &downloads->tasks[0], downloads->count++ * sizeof(downloads->tasks[0]));
    downloads->tasks[0] = (struct download_task){.url = clean, .path = destination,
                                                   .retryable = !cookies_count() && !strpbrk(clean, "?#")};
    downloads->directory = parent;
    downloads->file = -1;
    strcpy(downloads->leaf, leaf);
    for (unsigned i = 0; i < 8; ++i) {
        unsigned long long random;
        if (getrandom(&random, sizeof(random), 0) != (ssize_t)sizeof(random)) break;
        char candidate[64];
        snprintf(candidate, sizeof(candidate), ".wabael-%016llx.part", random);
        int fd = openat(parent, candidate, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0) {
            strcpy(downloads->temporary, candidate);
            downloads->file = fd;
            break;
        }
        if (errno != EEXIST) break;
    }
    if (downloads->file < 0) {
        snprintf(error, HTTP_ERROR_SIZE, "Unable to create download temporary file");
        finish(downloads, DOWNLOAD_FAILED, error);
        return false;
    }
    downloads->limit = (uint64_t)config->max_file_size_mib * 1024 * 1024;
    clock_gettime(CLOCK_MONOTONIC, &downloads->started);
    downloads->refreshed = downloads->started;
    downloads->request = http_start_options(clean,
        &(struct http_options){.session = true, .stream_limit = downloads->limit,
                               .sink = sink, .sink_context = downloads}, error);
    if (!downloads->request) finish(downloads, DOWNLOAD_FAILED, error);
    return downloads->request != NULL;
}

bool download_update(struct downloads *downloads)
{
    if (!downloads->request) return false;
    struct download_task *task = &downloads->tasks[0];
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    task->seconds = (double)(now.tv_sec - downloads->started.tv_sec) +
                    (double)(now.tv_nsec - downloads->started.tv_nsec) / 1e9;
    char error[HTTP_ERROR_SIZE];
    struct http_response response = {0};
    enum http_result result = http_update(downloads->request, &response, error);
    if (result != HTTP_DONE) task->expected = http_expected(downloads->request);
    if (result == HTTP_PENDING && task->expected <= downloads->limit) {
        double frame = (double)(now.tv_sec - downloads->refreshed.tv_sec) +
                       (double)(now.tv_nsec - downloads->refreshed.tv_nsec) / 1e9;
        if (frame < 0.25) return false;
        downloads->refreshed = now;
        return true;
    }
    if (task->expected > downloads->limit) {
        finish(downloads, DOWNLOAD_FAILED, "Download exceeds size limit");
    } else if (result != HTTP_DONE) {
        finish(downloads, DOWNLOAD_FAILED, *task->error ? task->error : error);
    } else {
        if (response.meta.declared_length[0]) {
            task->expected = strtoull(response.meta.declared_length, NULL, 10);
        }
        bool saved = fsync(downloads->file) == 0;
        if (close(downloads->file) != 0) saved = false;
        downloads->file = -1;
        saved = saved && linkat(downloads->directory, downloads->temporary,
                                downloads->directory, downloads->leaf, 0) == 0;
        finish(downloads, saved ? DOWNLOAD_COMPLETE : DOWNLOAD_FAILED,
               saved ? "" : "Unable to commit download; the destination may already exist");
    }
    http_response_free(&response);
    return true;
}

void download_cancel(struct downloads *downloads)
{
    if (downloads->request) finish(downloads, DOWNLOAD_CANCELLED, "Cancelled");
}

void download_clear(struct downloads *downloads)
{
    size_t keep = downloads->request ? 1 : 0;
    for (size_t i = keep; i < downloads->count; ++i) record_free(&downloads->tasks[i]);
    downloads->count = keep;
}
