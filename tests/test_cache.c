#include "cache.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static struct browser_page *document(size_t capacity)
{
    struct browser_page *page = calloc(1, sizeof(*page));
    assert(page);
    page->document.text_capacity = capacity;
    page->document.text = malloc(capacity);
    assert(page->document.text);
    return page;
}

int main(void)
{
    struct page_cache cache = {0};
    for (uint64_t id = 1; id <= CACHE_PAGES + 1; ++id) {
        cache_put(&cache, id, document(1024));
    }
    assert(cache.count == CACHE_PAGES);
    assert(!cache_peek(&cache, 1));
    assert(cache_peek(&cache, 2));

    struct browser_page *visited = cache_take(&cache, 2);
    assert(visited);
    cache_put(&cache, 2, visited);
    cache_put(&cache, CACHE_PAGES + 2, document(1024));
    assert(cache_peek(&cache, 2) == visited);
    assert(!cache_peek(&cache, 3));
    cache_clear(&cache);
    assert(cache.count == 0 && cache.bytes == 0);

    struct browser_page *page = document(CACHE_BYTES / 2);
    size_t size = page_memory(page);
    cache_put(&cache, 1, page);
    assert(cache.bytes == size);
    cache_put(&cache, 2, document(CACHE_BYTES / 2));
    assert(cache.count == 1 && cache.bytes == size);
    assert(!cache_peek(&cache, 1));
    cache_put(&cache, 3, document(CACHE_BYTES));
    assert(!cache_peek(&cache, 3));
    assert(cache_peek(&cache, 2));
    assert(cache.bytes <= CACHE_BYTES);
    cache_clear(&cache);
    assert(cache.count == 0 && cache.bytes == 0);
    puts("Cache size, memory budget, and eviction tests passed.");
    return 0;
}
