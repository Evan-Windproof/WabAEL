#ifndef WABAEL_RENDER_H
#define WABAEL_RENDER_H

#include "html.h"
#include <stdio.h>

bool render_html(FILE *output, const struct html_document *document, const char *final_url);

#endif
