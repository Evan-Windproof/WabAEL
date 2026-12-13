#ifndef WABAEL_HTTP_H
#define WABAEL_HTTP_H

#include <stdbool.h>
#include <stddef.h>

#define HTTP_MAX_BODY (8u * 1024u * 1024u)

struct http_response {
    unsigned char *body;
    size_t length;
    long status;
    bool https;
    char *url;
    char *content_type;
};

bool http_get(const char *url, struct http_response *response);
void http_response_free(struct http_response *response);

#endif
