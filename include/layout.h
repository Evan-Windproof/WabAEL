#ifndef WABAEL_LAYOUT_H
#define WABAEL_LAYOUT_H

#include "render.h"
#include <wchar.h>

#define LAYOUT_CLUSTER_MAX 5

struct layout_glyph {
    wchar_t text[LAYOUT_CLUSTER_MAX + 1];
    unsigned columns;
    bool tab;
};

struct visual_line {
    uint32_t start;
    uint32_t end;
};

struct text_layout {
    struct visual_line *lines;
    size_t count;
    size_t capacity;
};

void layout_locale(void);
size_t layout_next(const unsigned char *text, size_t length, unsigned column,
                   unsigned width, struct layout_glyph *glyph);
size_t layout_span_index(const struct rendered_page *page, size_t offset);
unsigned layout_style(const struct rendered_page *page, size_t offset, size_t *span);
bool layout_reflow(struct text_layout *layout, const struct rendered_page *page, unsigned width);
void layout_free(struct text_layout *layout);
size_t layout_line_at(const struct text_layout *layout, size_t offset);

size_t scroll_limit(size_t lines, size_t visible);
size_t scroll_move(size_t top, size_t lines, size_t visible, size_t amount, bool down);

#endif
