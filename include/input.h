#ifndef WABAEL_INPUT_H
#define WABAEL_INPUT_H

#include "url.h"
#include <stdbool.h>
#include <stddef.h>
#include <wchar.h>

#define INPUT_LIMIT URL_MAX_LENGTH

struct text_input {
    char text[INPUT_LIMIT + 1];
    size_t length;
    size_t cursor;
};

void input_set(struct text_input *input, const char *text);
bool input_insert(struct text_input *input, wchar_t character, size_t limit);
void input_move(struct text_input *input, bool right);
void input_delete(struct text_input *input, bool previous);
void input_delete_word(struct text_input *input);

#endif
