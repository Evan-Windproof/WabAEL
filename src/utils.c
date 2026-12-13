#include "utils.h"

#include <stdlib.h>
#include <string.h>

void secure_clear(void *data, size_t length)
{
    volatile unsigned char *bytes = data;
    while (length--) {
        *bytes++ = 0;
    }
}

void secure_free(char *text)
{
    if (text) {
        secure_clear(text, strlen(text));
        free(text);
    }
}

char *copy_string(const char *value)
{
    size_t length = strlen(value) + 1;
    char *copy = malloc(length);
    if (copy) {
        memcpy(copy, value, length);
    }
    return copy;
}

#include <stdint.h>

bool text_space(unsigned char byte)
{
    return byte == ' ' || (byte >= '\t' && byte <= '\r');
}

static unsigned char ascii_lower(unsigned char byte)
{
    return byte >= 'A' && byte <= 'Z' ? (unsigned char)(byte + ('a' - 'A')) : byte;
}

bool ascii_equal(const char *left, const char *right, size_t length)
{
    for (size_t index = 0; index < length; ++index) {
        if (ascii_lower((unsigned char)left[index]) != ascii_lower((unsigned char)right[index])) {
            return false;
        }
    }
    return true;
}

size_t utf8_decode(const unsigned char *bytes, size_t available, uint32_t *point)
{
    if (!available) return 0;
    unsigned char first = bytes[0];
    if (first < 0x80) {
        *point = first;
        return 1;
    }

    size_t size;
    uint32_t value;
    if (first >= 0xc2 && first <= 0xdf) {
        size = 2;
        value = first & 0x1f;
    } else if (first >= 0xe0 && first <= 0xef) {
        size = 3;
        value = first & 0x0f;
    } else if (first >= 0xf0 && first <= 0xf4) {
        size = 4;
        value = first & 0x07;
    } else {
        return 0;
    }

    if (available < size) {
        return 0;
    }
    for (size_t index = 1; index < size; ++index) {
        if ((bytes[index] & 0xc0) != 0x80) {
            return 0;
        }
        value = (value << 6) | (bytes[index] & 0x3f);
    }
    if ((size == 3 && value < 0x800) || (size == 4 && value < 0x10000) ||
        (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff) {
        return 0;
    }
    *point = value;
    return size;
}

bool utf8_valid(const unsigned char *data, size_t length)
{
    const unsigned char *end = data + length;
    while (data < end) {
        uint32_t point;
        size_t size = utf8_decode(data, (size_t)(end - data), &point);
        if (!size) {
            return false;
        }
        data += size;
    }
    return true;
}

bool bidi_control(uint32_t point)
{
    return point == 0x061c || point == 0x200e || point == 0x200f ||
           (point >= 0x202a && point <= 0x202e) || (point >= 0x2066 && point <= 0x2069);
}

static bool control_string(uint32_t point)
{
    return point == 0x90 || point == 0x98 || point == 0x9d || point == 0x9e ||
           point == 0x9f;
}

static const unsigned char *skip_sequence(const unsigned char *input,
                                          const unsigned char *end, uint32_t point)
{
    if (point == 0x1b && input < end) {
        switch (*input) {
        case '[': point = 0x9b; break;
        case ']': point = 0x9d; break;
        case 'P': point = 0x90; break;
        case 'X': point = 0x98; break;
        case '^': point = 0x9e; break;
        case '_': point = 0x9f; break;
        default:
            while (input < end && *input >= 0x20 && *input <= 0x2f) {
                ++input;
            }
            return input < end && *input >= 0x30 && *input <= 0x7e ? input + 1 : input;
        }
        ++input;
    }

    if (point == 0x9b) {
        while (input < end && *input >= 0x20 && *input <= 0x3f) {
            ++input;
        }
        return input < end && *input >= 0x40 && *input <= 0x7e ? input + 1 : input;
    }

    if (control_string(point)) {
        while (input < end && *input != '\n' && *input != '\r') {
            if (*input == 0x9c || (*input == '\a' && point == 0x9d)) {
                return input + 1;
            }
            if (end - input >= 2 && ((input[0] == 0x1b && input[1] == '\\') ||
                                    (input[0] == 0xc2 && input[1] == 0x9c))) {
                return input + 2;
            }
            uint32_t ignored;
            size_t size = utf8_decode(input, (size_t)(end - input), &ignored);
            input += size ? size : 1;
        }
    }
    return input;
}

size_t safe_character(const unsigned char **input, const unsigned char *end,
                      const unsigned char **character)
{
    const unsigned char *start = *input;
    uint32_t point;
    size_t size = utf8_decode(start, (size_t)(end - start), &point);
    if (size == 0) {
        point = *start;
        if (point < 0x80 || point > 0x9f) {
            *input = start + 1;
            *character = (const unsigned char *)"\xef\xbf\xbd";
            return 3;
        }
        size = 1;
    }

    *input = start + size;
    if (point == 0x1b || point == 0x9b || control_string(point)) {
        *input = skip_sequence(*input, end, point);
        return 0;
    }
    if ((point < 0x20 && point != '\n' && point != '\t' && point != '\r' &&
         point != '\f' && point != '\v') || (point >= 0x7f && point <= 0x9f)) {
        return 0;
    }
    if (bidi_control(point)) return 0;
    *character = start;
    return size;
}

bool filter_safe_text(text_writer write, void *context, const void *data, size_t length)
{
    if (!length) {
        return true;
    }
    const unsigned char *input = data;
    const unsigned char *end = input + length;
    while (input < end) {
        const unsigned char *character;
        size_t size = safe_character(&input, end, &character);
        if (size == 0) {
            continue;
        }
        if (size == 1 && *character == '\r') {
            if (input < end && *input == '\n') {
                ++input;
            }
            if (!write(context, (const unsigned char *)"\n", 1)) {
                return false;
            }
        } else if (size == 1 && (*character == '\f' || *character == '\v')) {
            if (!write(context, (const unsigned char *)" ", 1)) {
                return false;
            }
        } else if (!write(context, character, size)) {
            return false;
        }
    }
    return true;
}

static bool write_chunk(void *output, const unsigned char *text, size_t length)
{
    return fwrite(text, 1, length, output) == length;
}

bool write_safe_text(FILE *output, const void *data, size_t length)
{
    return filter_safe_text(write_chunk, output, data, length);
}
