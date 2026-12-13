#ifndef WABAEL_SEARCH_H
#define WABAEL_SEARCH_H

#include <stdbool.h>

struct search_provider {
    const char *name;
    const char *url_template;
};

extern const struct search_provider search_default;
bool search_set_provider(struct search_provider *provider, const char *url_template);
bool search_url(const struct search_provider *provider, const char *query, char **url,
                const char **error);
bool address_url(const struct search_provider *provider, const char *input, char **url,
                 const char **error);

#endif
