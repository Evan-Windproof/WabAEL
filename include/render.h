#ifndef WABAEL_RENDER_H
#define WABAEL_RENDER_H

#include "html.h"
#include <stdint.h>
#include <stdio.h>

enum render_style {
    RENDER_NORMAL = 0,
    RENDER_HEADING = 1,
    RENDER_LINK = 2,
    RENDER_CODE = 4
};

struct render_span {
    uint32_t start;
    uint32_t end;
    unsigned style;
};

struct rendered_page {
    unsigned char *text;
    size_t length;
    size_t text_capacity;
    struct render_span *spans;
    size_t span_count;
    size_t span_capacity;
};

/* Send text to a stream, or append it with semantic spans to an initialized page. */
bool render_html(FILE *output, struct rendered_page *page,
                 const struct html_document *document, const char *final_url);
bool render_plain(FILE *output, struct rendered_page *page, const void *data, size_t length);
void rendered_page_free(struct rendered_page *page);

#endif
