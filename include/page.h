#ifndef WABAEL_PAGE_H
#define WABAEL_PAGE_H

#include "http.h"
#include "internal.h"
#include "render.h"

struct browser_page {
    struct rendered_page document;
    char *url;
    long status;
    enum internal_page source;
    bool https;
    bool no_cache;
    uint64_t cookie_epoch;
    struct http_metadata meta;
};

bool page_render(FILE *output, struct rendered_page *page, const struct http_response *response,
                 char error[HTTP_ERROR_SIZE]);
struct browser_page *page_create(struct http_response *response, char error[HTTP_ERROR_SIZE]);
size_t page_memory(const struct browser_page *page);
void page_free(struct browser_page *page);

#endif
