#ifndef WABAEL_TUI_H
#define WABAEL_TUI_H

#include "http.h"
#include "render.h"

bool tui_run(const struct rendered_page *page, const struct http_response *response);

#endif
