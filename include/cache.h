#ifndef WABAEL_CACHE_H
#define WABAEL_CACHE_H

#include "page.h"

#define CACHE_PAGES 8u
#define CACHE_BYTES (16u * 1024u * 1024u)

struct cached_page {
    uint64_t id;
    size_t bytes;
    struct browser_page *page;
};

struct page_cache {
    struct cached_page entries[CACHE_PAGES];
    size_t count;
    size_t bytes;
};

const struct browser_page *cache_peek(const struct page_cache *cache, uint64_t id);
struct browser_page *cache_take(struct page_cache *cache, uint64_t id);
/* Takes ownership, including when the document exceeds the cache budget. */
void cache_put(struct page_cache *cache, uint64_t id, struct browser_page *page);
void cache_trim(struct page_cache *cache, size_t allowance);
void cache_clear(struct page_cache *cache);

#endif
