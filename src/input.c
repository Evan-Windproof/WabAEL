#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif

#include "input.h"
#include "utils.h"

#include <limits.h>
#include <string.h>
#include <wctype.h>

static size_t previous_byte(const struct text_input *input, size_t offset)
{
    if (offset) {
        do {
            --offset;
        } while (offset && ((unsigned char)input->text[offset] & 0xc0) == 0x80);
    }
    return offset;
}

static size_t next_byte(const struct text_input *input, size_t offset)
{
    if (offset < input->length) {
        do {
            ++offset;
        } while (((unsigned char)input->text[offset] & 0xc0) == 0x80);
    }
    return offset;
}

void input_set(struct text_input *input, const char *text)
{
    *input = (struct text_input){0};
    const unsigned char *source = (const unsigned char *)text;
    const unsigned char *end = source + strlen(text);
    while (source < end) {
        const unsigned char *character;
        size_t size = safe_character(&source, end, &character);
        if (input->length + size > INPUT_LIMIT) {
            break;
        }
        if (size && !(size == 1 && *character < 0x20)) {
            memcpy(input->text + input->length, character, size);
            input->length += size;
        }
    }
    input->cursor = input->length;
}

static bool insert_bytes(struct text_input *input, const void *bytes, size_t length, size_t limit)
{
    if (limit > INPUT_LIMIT || input->length > limit || length > limit - input->length) {
        return false;
    }
    memmove(input->text + input->cursor + length, input->text + input->cursor,
            input->length - input->cursor + 1);
    memcpy(input->text + input->cursor, bytes, length);
    input->cursor += length;
    input->length += length;
    return true;
}

static bool printable(wchar_t character)
{
    return character >= 0x20 && !(character >= 0x7f && character <= 0x9f) &&
           wcwidth(character) >= 0;
}

bool input_insert(struct text_input *input, wchar_t character, size_t limit)
{
    if (!printable(character)) {
        return false;
    }
    char bytes[MB_LEN_MAX];
    mbstate_t state = {0};
    size_t length = wcrtomb(bytes, character, &state);
    return length != (size_t)-1 && insert_bytes(input, bytes, length, limit);
}

void input_paste_byte(struct text_input *input, struct paste_input *paste,
                     unsigned char byte, size_t limit)
{
    if (paste->full) {
        return;
    }
    if (!paste->used || (byte & 0xc0) != 0x80) {
        paste->used = 0;
        if (byte < 0x80) {
            paste->expected = 1;
            if (byte == '\r' || byte == '\n' || byte == '\t') {
                byte = ' ';
            }
        } else if (byte >= 0xc2 && byte <= 0xf4) {
            paste->expected = byte < 0xe0 ? 2 : byte < 0xf0 ? 3 : 4;
        } else {
            return;
        }
    }

    paste->bytes[paste->used++] = byte;
    if (paste->used == paste->expected) {
        uint32_t point;
        size_t length = utf8_decode(paste->bytes, paste->used, &point);
        paste->used = 0;
        if (length && printable((wchar_t)point)) {
            /* Keep a prefix: a shorter character later in the paste cannot fill the remainder. */
            paste->full = !insert_bytes(input, paste->bytes, length, limit);
        }
    }
}

void input_move(struct text_input *input, bool right)
{
    input->cursor = right ? next_byte(input, input->cursor) : previous_byte(input, input->cursor);
}

static void remove_bytes(struct text_input *input, size_t start, size_t end)
{
    memmove(input->text + start, input->text + end, input->length - end + 1);
    input->length -= end - start;
    input->cursor = start;
}

void input_delete(struct text_input *input, bool previous)
{
    if (previous) {
        remove_bytes(input, previous_byte(input, input->cursor), input->cursor);
    } else {
        remove_bytes(input, input->cursor, next_byte(input, input->cursor));
    }
}

static bool space_at(const struct text_input *input, size_t offset)
{
    uint32_t point;
    return utf8_decode((const unsigned char *)input->text + offset, input->length - offset,
                       &point) && iswspace((wint_t)point);
}

void input_delete_word(struct text_input *input)
{
    size_t start = input->cursor;
    while (start && space_at(input, previous_byte(input, start))) {
        start = previous_byte(input, start);
    }
    while (start && !space_at(input, previous_byte(input, start))) {
        start = previous_byte(input, start);
    }
    remove_bytes(input, start, input->cursor);
}
