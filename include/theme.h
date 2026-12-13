#ifndef WABAEL_THEME_H
#define WABAEL_THEME_H

#include <curses.h>

enum theme_role {
    THEME_TEXT, THEME_LABEL, THEME_URL, THEME_LINK, THEME_HEADING, THEME_OK,
    THEME_WARNING, THEME_ERROR, THEME_ROLE_COUNT
};

struct theme_style {
    attr_t attrs;
    short pair;
};

struct theme {
    struct theme_style roles[THEME_ROLE_COUNT];
};

void theme_init(struct theme *theme);

#endif
