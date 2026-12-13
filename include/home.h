#ifndef WABAEL_HOME_H
#define WABAEL_HOME_H

#include "page.h"
#include "search.h"

#define HOME_URL "wabael://home"

struct browser_page *home_page(const struct search_provider *provider);

#endif
