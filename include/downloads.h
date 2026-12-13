#ifndef WABAEL_DOWNLOADS_H
#define WABAEL_DOWNLOADS_H

#include "config.h"
#include "http.h"

#define DOWNLOAD_TASK_LIMIT 24u

enum download_status { DOWNLOAD_ACTIVE, DOWNLOAD_COMPLETE, DOWNLOAD_FAILED, DOWNLOAD_CANCELLED };

struct download_task {
    char *path, *url;
    char error[HTTP_ERROR_SIZE];
    enum download_status status;
    bool retryable;
    uint64_t bytes, expected;
    double seconds;
};

struct downloads {
    struct download_task tasks[DOWNLOAD_TASK_LIMIT];
    size_t count;
    struct http_request *request;
    int directory, file;
    char leaf[STORAGE_PATH], temporary[64];
    uint64_t limit;
    struct timespec started, refreshed;
};

bool download_path(const struct browser_config *config, const char *url, const char *disposition,
                   char path[STORAGE_PATH]);
bool download_start(struct downloads *downloads, const struct browser_config *config,
                    const char *url, const char *path, char error[HTTP_ERROR_SIZE]);
bool download_update(struct downloads *downloads);
void download_cancel(struct downloads *downloads);
void download_clear(struct downloads *downloads);

#endif
