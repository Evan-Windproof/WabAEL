#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif

#include "layout.h"
#include "utils.h"

#include <locale.h>
#include <stdlib.h>

#define LAYOUT_LINE_LIMIT (16u * 1024u * 1024u / sizeof(struct visual_line))

void layout_locale(void)
{
    if (!setlocale(LC_CTYPE, "") || MB_CUR_MAX == 1) {
        setlocale(LC_CTYPE, "C.UTF-8");
    }
}

size_t layout_next(const unsigned char *text, size_t length, unsigned column,
                   unsigned width, struct layout_glyph *glyph)
{
    *glyph = (struct layout_glyph){0};
    if (*text == '\t') {
        unsigned tab_width = 8 - column % 8;
        glyph->tab = true;
        glyph->columns = tab_width > width ? width : tab_width;
        return 1;
    }

    uint32_t point;
    size_t used = utf8_decode(text, length, &point);
    if (!used) {
        point = 0xfffd;
        used = 1;
    }
    wchar_t character = (wchar_t)point;
    int columns = wcwidth(character);
    size_t count = 1;
    if (columns == 0 && point >= 0xa0) {
        glyph->text[0] = L'\u25cc';
        glyph->text[count++] = character;
        columns = 1;
    } else if (columns < 1 || (unsigned)columns > width) {
        glyph->text[0] = L'?';
        columns = 1;
    } else {
        glyph->text[0] = character;
    }

    while (used < length) {
        uint32_t mark;
        size_t bytes = utf8_decode(text + used, length - used, &mark);
        if (!bytes || mark < 0xa0 || bidi_control(mark) || wcwidth((wchar_t)mark) != 0) {
            break;
        }
        if (count < LAYOUT_CLUSTER_MAX) {
            glyph->text[count++] = (wchar_t)mark;
        }
        used += bytes;
    }
    glyph->columns = (unsigned)columns;
    return used;
}

size_t layout_span_index(const struct rendered_page *page, size_t offset)
{
    size_t low = 0;
    size_t high = page->span_count;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        if (page->spans[mid].end <= offset) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return low;
}

unsigned layout_style(const struct rendered_page *page, size_t offset, size_t *span)
{
    while (*span < page->span_count && page->spans[*span].end <= offset) {
        ++*span;
    }
    return *span < page->span_count && page->spans[*span].start <= offset
        ? page->spans[*span].style : RENDER_NORMAL;
}

static bool append_line(struct text_layout *layout, size_t start, size_t end)
{
    if (layout->count == layout->capacity) {
        if (layout->capacity == LAYOUT_LINE_LIMIT) {
            return false;
        }
        size_t capacity = layout->capacity ? layout->capacity * 2 : 128;
        if (capacity > LAYOUT_LINE_LIMIT) {
            capacity = LAYOUT_LINE_LIMIT;
        }
        struct visual_line *lines = realloc(layout->lines, capacity * sizeof(*lines));
        if (!lines) {
            return false;
        }
        layout->lines = lines;
        layout->capacity = capacity;
    }
    layout->lines[layout->count++] =
        (struct visual_line){.start = (uint32_t)start, .end = (uint32_t)end};
    return true;
}

static bool soft_space(const struct rendered_page *page, size_t position, size_t *span)
{
    return position < page->length && page->text[position] == ' ' &&
           !(layout_style(page, position, span) & RENDER_CODE);
}

/* Return the next logical offset, keeping a separate end for spaces omitted at a wrap. */
static size_t visual_line_end(const struct rendered_page *page, size_t start, unsigned width,
                              size_t *end)
{
    size_t position = start;
    size_t span = layout_span_index(page, start);
    size_t break_end = start;
    size_t break_next = start;
    unsigned column = 0;
    bool leading = true;

    while (position < page->length && page->text[position] != '\n') {
        if (!leading && soft_space(page, position, &span)) {
            break_end = position;
            size_t next = position + 1;
            while (soft_space(page, next, &span)) {
                ++next;
            }
            break_next = next;
            if (next - position > width - column) {
                *end = position;
                return next + (next < page->length && page->text[next] == '\n');
            }
            column += (unsigned)(next - position);
            position = next;
            continue;
        }

        struct layout_glyph glyph;
        size_t size = layout_next(page->text + position, page->length - position,
                                  column, width, &glyph);
        if (glyph.columns == 2 && position > start && !leading) {
            if (break_next != position) {
                break_end = position;
                break_next = position;
            }
        }
        if (glyph.columns > width - column) {
            break;
        }
        if (page->text[position] != ' ' && !glyph.tab) {
            leading = false;
        }
        column += glyph.columns;
        position += size;
        if (glyph.columns == 2) {
            break_end = position;
            break_next = position;
        }
    }

    *end = position;
    if (position == page->length || page->text[position] == '\n') {
        return position + (position < page->length);
    }
    if (break_next > start) {
        *end = break_end;
        return break_next;
    }
    return position;
}

bool layout_reflow(struct text_layout *layout, const struct rendered_page *page, unsigned width)
{
    if (!width || page->length > UINT32_MAX) {
        return false;
    }
    layout->count = 0;
    for (size_t start = 0; start < page->length;) {
        size_t end;
        size_t next = visual_line_end(page, start, width, &end);
        if (!append_line(layout, start, end)) {
            return false;
        }
        start = next;
    }
    return true;
}

void layout_free(struct text_layout *layout)
{
    free(layout->lines);
    *layout = (struct text_layout){0};
}

size_t layout_line_at(const struct text_layout *layout, size_t offset)
{
    size_t low = 0;
    size_t high = layout->count;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        if (layout->lines[mid].start <= offset) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return low ? low - 1 : 0;
}

size_t scroll_limit(size_t lines, size_t visible)
{
    return lines > visible ? lines - visible : 0;
}

size_t scroll_move(size_t top, size_t lines, size_t visible, size_t amount, bool down)
{
    size_t limit = scroll_limit(lines, visible);
    if (top > limit) {
        top = limit;
    }
    if (down) {
        return amount > limit - top ? limit : top + amount;
    }
    return amount > top ? 0 : top - amount;
}
