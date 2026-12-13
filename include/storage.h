#ifndef WABAEL_STORAGE_H
#define WABAEL_STORAGE_H

#include <stdbool.h>
#include <stddef.h>

#define CONFIG_BYTES (256u * 1024u)
#define DATA_BYTES (16u * 1024u * 1024u)
#define STORAGE_PATH 4096

enum storage_result { STORAGE_OK, STORAGE_MISSING, STORAGE_ERROR };
enum xdg_kind { XDG_CONFIG, XDG_DATA, XDG_STATE };
bool storage_path(char out[STORAGE_PATH], enum xdg_kind kind, const char *name);
enum storage_result storage_read(const char *path, size_t limit, char **data, size_t *length);
typedef bool (*storage_update)(const char *old, size_t size, char **data, size_t *length, void *context);
/* The callback runs under the lock. A null result deletes the managed file. */
bool storage_edit(const char *path, size_t limit, storage_update update, void *context);
bool storage_replace(const char *path, size_t limit, storage_update update, void *context);
bool storage_clear(const char *path, size_t limit);
long long storage_size(const char *path);

int storage_open_parent(const char *path, char leaf[STORAGE_PATH], bool create);
#endif
