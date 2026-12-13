#ifndef WABAEL_UTILS_H
#define WABAEL_UTILS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdint.h>

#define WABAEL_VERSION "0.7.0-dev"

void secure_clear(void *data, size_t length);
void secure_free(char *text);
char *copy_string(const char *value);
bool text_space(unsigned char byte);
bool ascii_equal(const char *left, const char *right, size_t length);

size_t utf8_decode(const unsigned char *bytes, size_t available, uint32_t *point);
bool bidi_control(uint32_t point);
bool utf8_valid(const unsigned char *data, size_t length);

/* Advances over one printable character, or an entire discarded control sequence.
 * Malformed UTF-8 is returned as the replacement character. */
size_t safe_character(const unsigned char **input, const unsigned char *end,
                      const unsigned char **character);
typedef bool (*text_writer)(void *context, const unsigned char *text, size_t length);
bool filter_safe_text(text_writer write, void *context, const void *data, size_t length);
bool write_safe_text(FILE *output, const void *data, size_t length);

#endif
