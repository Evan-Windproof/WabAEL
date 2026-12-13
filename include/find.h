#ifndef WABAEL_FIND_H
#define WABAEL_FIND_H

#include "render.h"

#define FIND_QUERY_LIMIT 1024u
#define FIND_MATCH_LIMIT 4096u

struct find_match {
    uint32_t start;
    uint32_t end;
};

struct page_find {
    char query[FIND_QUERY_LIMIT + 1];
    struct find_match *matches;
    size_t count;
    size_t current;
    bool truncated;
    uint64_t document_id;
};

bool find_text(struct page_find *find, const struct rendered_page *document, const char *query);
size_t find_index_at(const struct page_find *find, size_t offset);
void find_free(struct page_find *find);

#endif
