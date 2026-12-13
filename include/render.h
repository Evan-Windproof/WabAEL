#ifndef WABAEL_RENDER_H
#define WABAEL_RENDER_H

#include "html.h"
#include "forms.h"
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
    uint32_t link;
};

struct render_link {
    char *url;
    uint32_t offset;
    unsigned action;
    uint64_t value;
};

struct render_anchor {
    xmlChar *name;
    uint32_t offset;
    bool legacy;
};

struct rendered_page {
    unsigned char *text;
    size_t length;
    size_t text_capacity;
    struct render_span *spans;
    size_t span_count;
    size_t span_capacity;
    struct render_link *links;
    size_t link_count;
    size_t link_capacity;
    size_t link_bytes;
    struct render_anchor *anchors;
    size_t anchor_count;
    size_t anchor_capacity;
    size_t anchor_bytes;
    char title[256];
    struct forms *forms;
};

/* Send text to a stream, or append it with semantic spans to an initialized page. */
bool render_html(FILE *output, struct rendered_page *page,
                 const struct html_document *document, const char *final_url);
bool render_plain(FILE *output, struct rendered_page *page, const void *data, size_t length);
/* fragment is the encoded part following '#'. */
bool rendered_anchor_offset(const struct rendered_page *page, const char *fragment, size_t *offset);
bool render_local_link(struct rendered_page *page, const char *label, const char *url,
                       unsigned action, uint64_t value);
void rendered_page_free(struct rendered_page *page);

#endif
