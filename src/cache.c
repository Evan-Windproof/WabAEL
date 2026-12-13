#include "cache.h"

#include <string.h>

const struct browser_page *cache_peek(const struct page_cache *cache, uint64_t id)
{
    for (size_t index = 0; index < cache->count; ++index) {
        if (cache->entries[index].id == id) {
            return cache->entries[index].page;
        }
    }
    return NULL;
}

static struct browser_page *remove_entry(struct page_cache *cache, size_t index)
{
    struct cached_page entry = cache->entries[index];
    --cache->count;
    cache->bytes -= entry.bytes;
    memmove(&cache->entries[index], &cache->entries[index + 1],
            (cache->count - index) * sizeof(*cache->entries));
    return entry.page;
}

struct browser_page *cache_take(struct page_cache *cache, uint64_t id)
{
    for (size_t index = 0; index < cache->count; ++index) {
        if (cache->entries[index].id == id) {
            return remove_entry(cache, index);
        }
    }
    return NULL;
}

void cache_put(struct page_cache *cache, uint64_t id, struct browser_page *page)
{
    size_t bytes = page_memory(page);
    if (bytes > CACHE_BYTES) {
        page_free(page);
        return;
    }

    page_free(cache_take(cache, id));
    while (cache->count == CACHE_PAGES || bytes > CACHE_BYTES - cache->bytes) {
        page_free(remove_entry(cache, 0));
    }
    cache->entries[cache->count++] = (struct cached_page){id, bytes, page};
    cache->bytes += bytes;
}

void cache_trim(struct page_cache *cache, size_t allowance)
{
    while (cache->bytes > allowance) {
        page_free(remove_entry(cache, 0));
    }
}

void cache_clear(struct page_cache *cache)
{
    while (cache->count) {
        page_free(remove_entry(cache, cache->count - 1));
    }
}
