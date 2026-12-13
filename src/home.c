#include "home.h"
#include "utils.h"

#include <stdlib.h>
#include <string.h>

struct browser_page *home_page(const struct search_provider *provider)
{
    struct browser_page *page = calloc(1, sizeof(*page));
    if (!page) {
        return NULL;
    }
    char text[256];
    snprintf(text, sizeof(text),
             "WabAEL\n\nThe Web, in its purest form.\n\n"
             "Search the web or enter an address\n\n%s\n\n"
             "Enter or Ctrl+L to start\n\nText Only · No Telemetry\n",
             provider->name);
    page->url = copy_string(HOME_URL);
    if (!page->url || !render_plain(NULL, &page->document, text, strlen(text))) {
        page_free(page);
        return NULL;
    }
    page->source = INTERNAL_HOME;
    memcpy(page->document.title, "Home", sizeof("Home"));
    return page;
}
