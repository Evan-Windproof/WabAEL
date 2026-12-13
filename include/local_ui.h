#ifndef WABAEL_LOCAL_UI_H
#define WABAEL_LOCAL_UI_H

#include "input.h"
#include "keybindings.h"
#include "navigation.h"

enum local_mode { LOCAL_IDLE, LOCAL_EDITING, LOCAL_CONFIRMING };
struct local_interaction {
    enum local_mode mode;
    unsigned action;
    uint64_t value;
    enum internal_page source;
    char prompt[96];
    char bookmark_url[URL_MAX_LENGTH + 1];
    char bookmark_title[RECORD_TITLE + 1];
};

bool local_select(struct local_interaction *ui, struct navigation *nav, size_t number,
                  struct text_input *input);
void local_bookmark(struct local_interaction *ui, struct navigation *nav, struct text_input *input);
void local_submit(struct local_interaction *ui, struct navigation *nav, const char *text,
                  struct key_bindings *bindings);

#endif
