#include "layout.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void expect_lines(const unsigned char *text, unsigned width, const struct render_span *code,
                         const char *const *expected, size_t count)
{
    struct rendered_page page = {
        .text = (unsigned char *)text, .length = strlen((const char *)text),
        .spans = (struct render_span *)code, .span_count = code ? 1 : 0
    };
    struct text_layout layout = {0};
    assert(layout_reflow(&layout, &page, width));
    assert(layout.count == count);
    for (size_t index = 0; index < count; ++index) {
        struct visual_line line = layout.lines[index];
        assert(line.end - line.start == strlen(expected[index]));
        assert(memcmp(text + line.start, expected[index], line.end - line.start) == 0);
        assert(layout_line_at(&layout, line.start) == index);
        if (line.start < line.end) {
            assert(layout_line_at(&layout, line.end - 1) == index);
        }
    }
    layout_free(&layout);
}

int main(void)
{
    layout_locale();
    expect_lines((const unsigned char *)"alpha beta gamma", 10, NULL,
                 (const char *[]){"alpha beta", "gamma"}, 2);
    expect_lines((const unsigned char *)"alpha beta gamma", 7, NULL,
                 (const char *[]){"alpha", "beta", "gamma"}, 3);
    expect_lines((const unsigned char *)"简體日本한국", 5, NULL,
                 (const char *[]){"简體", "日本", "한국"}, 3);
    expect_lines((const unsigned char *)"ab 中國 cd", 7, NULL,
                 (const char *[]){"ab 中國", "cd"}, 2);
    expect_lines((const unsigned char *)"abcdefghijklmn", 5, NULL,
                 (const char *[]){"abcde", "fghij", "klmn"}, 3);
    expect_lines((const unsigned char *)"https://example.test/long", 10, NULL,
                 (const char *[]){"https://ex", "ample.test", "/long"}, 3);
    expect_lines((const unsigned char *)"a    \n\n", 3, NULL,
                 (const char *[]){"a", ""}, 2);
    expect_lines((const unsigned char *)"", 6, NULL, NULL, 0);
    expect_lines((const unsigned char *)"    abcdef\n\tcall()", 6,
                 &(struct render_span){.start = 0, .end = 19, .style = RENDER_CODE},
                 (const char *[]){"    ab", "cdef", "\t", "call()"}, 4);

    struct layout_glyph glyph;
    assert(layout_next((const unsigned char *)"A", 1, 0, 6, &glyph) == 1);
    assert(glyph.columns == 1 && glyph.text[0] == L'A');
    assert(layout_next((const unsigned char *)"Ａ", 3, 0, 6, &glyph) == 3);
    assert(glyph.columns == 2 && glyph.text[0] == L'Ａ');
    assert(layout_next((const unsigned char *)"e\xcc\x81", 3, 0, 6, &glyph) == 3);
    assert(glyph.columns == 1 && glyph.text[0] == L'e' && glyph.text[1] == L'\u0301');
    assert(layout_next((const unsigned char *)"\xff", 1, 0, 6, &glyph) == 1);
    assert(glyph.columns == 1 && glyph.text[0] == L'\ufffd');
    assert(layout_next((const unsigned char *)"中", 3, 0, 1, &glyph) == 3);
    assert(glyph.columns == 1 && glyph.text[0] == L'?');

    const unsigned char text[] = "one two three four five six";
    struct rendered_page page = {.text = (unsigned char *)text, .length = sizeof(text) - 1};
    struct text_layout layout = {0};
    assert(layout_reflow(&layout, &page, 7));
    size_t anchor = layout.lines[2].start;
    assert(layout_reflow(&layout, &page, 14));
    size_t reflowed = layout_line_at(&layout, anchor);
    assert(layout.lines[reflowed].start <= anchor && anchor < layout.lines[reflowed].end);
    layout_free(&layout);

    assert(scroll_limit(9, 4) == 5);
    assert(scroll_limit(1, 4) == 0);
    assert(scroll_move(0, 9, 4, 1, false) == 0);
    assert(scroll_move(3, 9, 4, 4, true) == 5);
    assert(scroll_move(5, 9, 4, 1, true) == 5);
    assert(scroll_move(5, 9, 4, 4, false) == 1);
    assert(scroll_move(0, 0, 4, 4, true) == 0);
    puts("Layout and scroll tests passed.");
    return 0;
}
