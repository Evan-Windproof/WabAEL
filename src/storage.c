#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE 1
#include "storage.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static bool absolute_path(const char *path)
{
    if (!path || *path != '/' || strlen(path) >= STORAGE_PATH) {
        return false;
    }
    for (const char *part = path; *part;) {
        part += strspn(part, "/");
        size_t size = strcspn(part, "/");
        if ((size == 1 && part[0] == '.') || (size == 2 && !memcmp(part, "..", 2))) {
            return false;
        }
        part += size;
    }
    return true;
}

bool storage_path(char out[STORAGE_PATH], enum xdg_kind kind, const char *name)
{
    static const char *const vars[] = {"XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME"};
    static const char *const defaults[] = {"/.config", "/.local/share", "/.local/state"};
    const char *base = getenv(vars[kind]);
    const char *suffix = "";
    if (!absolute_path(base) || strlen(base) + strlen(name) + sizeof("/wabael/") > STORAGE_PATH) {
        base = getenv("HOME");
        suffix = defaults[kind];
    }
    if (!absolute_path(base)) {
        out[0] = 0;
        return false;
    }
    int n = snprintf(out, STORAGE_PATH, "%s%s/wabael/%s", base, suffix, name);
    if (n < 0 || n >= STORAGE_PATH) {
        out[0] = 0;
        return false;
    }
    return true;
}

static bool component(const char *name)
{
    return *name && strcmp(name, ".") && strcmp(name, "..");
}

int storage_open_parent(const char *path, char leaf[STORAGE_PATH], bool create)
{
    if (*path != '/' || strlen(path) >= STORAGE_PATH) {
        errno = EINVAL;
        return -1;
    }
    char buffer[STORAGE_PATH];
    memcpy(buffer, path, strlen(path) + 1);
    char *last = strrchr(buffer, '/');
    strcpy(leaf, last + 1);
    *last = 0;
    if (!component(leaf)) {
        errno = EINVAL;
        return -1;
    }
    int dir = open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    char *state = NULL;
    for (char *part = strtok_r(buffer, "/", &state); dir >= 0 && part;
         part = strtok_r(NULL, "/", &state)) {
        if (!component(part)) {
            close(dir);
            errno = EINVAL;
            return -1;
        }
        int next = openat(dir, part, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0 && errno == ENOENT && create) {
            if (mkdirat(dir, part, 0700) == 0 || errno == EEXIST) {
                next = openat(dir, part, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
            }
        }
        int error = errno;
        close(dir);
        errno = error;
        dir = next;
    }
    return dir;
}

static bool checked_file(int fd, struct stat *st)
{
    return fstat(fd, st) == 0 && S_ISREG(st->st_mode) && st->st_uid == geteuid() &&
           !(st->st_mode & 0022) && st->st_nlink <= 1;
}

static enum storage_result read_at(int dir, const char *leaf, size_t limit,
                                   char **data, size_t *length)
{
    int fd = openat(dir, leaf, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return errno == ENOENT ? STORAGE_MISSING : STORAGE_ERROR;
    }
    struct stat st;
    if (!checked_file(fd, &st) || st.st_size < 0 || (unsigned long long)st.st_size > limit) {
        close(fd);
        return STORAGE_ERROR;
    }
    size_t size = (size_t)st.st_size;
    char *buffer = malloc(size + 1);
    if (!buffer) {
        close(fd);
        return STORAGE_ERROR;
    }
    size_t used = 0;
    while (used < size) {
        ssize_t count = read(fd, buffer + used, size - used);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            free(buffer);
            close(fd);
            return STORAGE_ERROR;
        }
        used += (size_t)count;
    }
    char extra;
    ssize_t count;
    do {
        count = read(fd, &extra, 1);
    } while (count < 0 && errno == EINTR);
    if (close(fd) != 0 || count != 0 || memchr(buffer, 0, size)) {
        free(buffer);
        return STORAGE_ERROR;
    }
    buffer[size] = 0;
    *data = buffer;
    *length = size;
    return STORAGE_OK;
}

enum storage_result storage_read(const char *path, size_t limit, char **data, size_t *length)
{
    *data = NULL;
    *length = 0;
    char leaf[STORAGE_PATH];
    int dir = storage_open_parent(path, leaf, false);
    if (dir < 0) {
        return errno == ENOENT ? STORAGE_MISSING : STORAGE_ERROR;
    }
    enum storage_result result = read_at(dir, leaf, limit, data, length);
    close(dir);
    return result;
}

static bool write_at(int dir, const char *leaf, const char *data, size_t size)
{
    char temporary[80];
    int fd = -1;
    for (unsigned attempt = 0; attempt < 256; ++attempt) {
        snprintf(temporary, sizeof(temporary), ".wabael-%ld-%u.tmp", (long)getpid(), attempt);
        fd = openat(dir, temporary, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0 || errno != EEXIST) {
            break;
        }
    }
    if (fd < 0) {
        return false;
    }
    size_t used = 0;
    while (used < size) {
        ssize_t count = write(fd, data + used, size - used);
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            break;
        }
        used += (size_t)count;
    }
    bool ok = used == size && fsync(fd) == 0;
    if (close(fd) != 0) {
        ok = false;
    }
    if (ok && renameat(dir, temporary, dir, leaf) == 0) {
        /* The replacement is already committed even if the directory cannot be synced. */
        (void)fsync(dir);
        return true;
    }
    unlinkat(dir, temporary, 0);
    return false;
}

enum storage_operation { CHANGE, REPLACE, REMOVE };

static bool edit(const char *path, size_t limit, storage_update update, void *context,
                 enum storage_operation operation)
{
    char leaf[STORAGE_PATH];
    bool create = operation != REMOVE;
    int dir = storage_open_parent(path, leaf, create);
    if (dir < 0) {
        return !create && errno == ENOENT;
    }

    struct stat st;
    bool success = false;
    if (fstat(dir, &st) != 0 || st.st_uid != geteuid() || !(st.st_mode & S_IWUSR) || (st.st_mode & 0022)) {
        close(dir);
        return false;
    }
    if (!create && fstatat(dir, leaf, &st, AT_SYMLINK_NOFOLLOW) != 0 && errno == ENOENT) {
        close(dir);
        return true;
    }

    /* One permanent lock inode per directory prevents a rename/unlink race between writers. */
    int lock = openat(dir, ".wabael.lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600);
    if (lock >= 0 && checked_file(lock, &st) && flock(lock, LOCK_EX) == 0) {
        char *old = NULL;
        char *data = NULL;
        size_t old_size = 0;
        size_t size = 0;
        enum storage_result state;
        if (operation != CHANGE) {
            /* Explicit replacement and deletion can recover oversized or malformed files. */
            int fd = openat(dir, leaf, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                state = errno == ENOENT ? STORAGE_MISSING : STORAGE_ERROR;
            } else {
                state = checked_file(fd, &st) ? STORAGE_OK : STORAGE_ERROR;
                close(fd);
            }
        } else {
            state = read_at(dir, leaf, limit, &old, &old_size);
        }
        if (state != STORAGE_ERROR && update(old ? old : "", old_size, &data, &size, context)) {
            if (data) {
                success = size <= limit && write_at(dir, leaf, data, size);
            } else {
                success = unlinkat(dir, leaf, 0) == 0 || errno == ENOENT;
                if (success) {
                    (void)fsync(dir);
                }
            }
        }
        free(old);
        free(data);
    }
    if (lock >= 0) {
        close(lock);
    }
    close(dir);
    return success;
}

bool storage_edit(const char *path, size_t limit, storage_update update, void *context)
{
    return edit(path, limit, update, context, CHANGE);
}

bool storage_replace(const char *path, size_t limit, storage_update update, void *context)
{
    return edit(path, limit, update, context, REPLACE);
}

static bool clear_data(const char *old, size_t size, char **data, size_t *length, void *context)
{
    (void)old;
    (void)size;
    (void)data;
    (void)length;
    (void)context;
    return true;
}

bool storage_clear(const char *path, size_t limit)
{
    return edit(path, limit, clear_data, NULL, REMOVE);
}

long long storage_size(const char *path)
{
    char leaf[STORAGE_PATH];
    int dir = storage_open_parent(path, leaf, false);
    if (dir < 0) {
        return errno == ENOENT ? 0 : -1;
    }
    int fd = openat(dir, leaf, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    struct stat st;
    long long size = fd < 0 && errno == ENOENT ? 0 :
                     fd >= 0 && checked_file(fd, &st) ? (long long)st.st_size : -1;
    if (fd >= 0) {
        close(fd);
    }
    close(dir);
    return size;
}
