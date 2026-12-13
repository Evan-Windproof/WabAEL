#ifndef WABAEL_URL_H
#define WABAEL_URL_H

#include <stddef.h>
#include <stdbool.h>

#define URL_MAX_LENGTH (16u * 1024u)

enum url_status {
    URL_OK,
    URL_INVALID,
    URL_NO_MEMORY
};

/* Successful calls return a string owned by the caller. Release it with free. */
enum url_status url_from_argument(const char *argument, char **result);
enum url_status url_resolve(const char *base, const char *reference, char **result);

bool url_same_origin(const char *left, const char *right);
bool url_https(const char *url);
bool url_same_document(const char *left, const char *right);

#endif
