#ifndef WABAEL_UTILS_H
#define WABAEL_UTILS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#define WABAEL_VERSION "0.1.0-dev"

bool text_space(unsigned char byte);
bool ascii_equal(const char *left, const char *right, size_t length);

bool utf8_valid(const unsigned char *data, size_t length);

/* Advances over one printable character, or an entire discarded control sequence.
 * Malformed UTF-8 is returned as the replacement character. */
size_t safe_character(const unsigned char **input, const unsigned char *end,
                      const unsigned char **character);
bool write_safe_text(FILE *output, const void *data, size_t length);

#endif
