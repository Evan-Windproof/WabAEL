#include "find.h"
#include "utils.h"

#include <stdlib.h>
#include <string.h>
#include <wctype.h>

bool find_text(struct page_find *find, const struct rendered_page *document, const char *query)
{
    size_t length = strlen(query);
    if (length > FIND_QUERY_LIMIT) {
        return false;
    }
    if (!length) {
        find_free(find);
        return true;
    }

    wint_t needle[FIND_QUERY_LIMIT];
    size_t count = 0;
    for (size_t offset = 0; offset < length;) {
        uint32_t point;
        size_t bytes = utf8_decode((const unsigned char *)query + offset, length - offset, &point);
        if (!bytes) {
            return false;
        }
        needle[count++] = towlower((wint_t)point);
        offset += bytes;
    }

    size_t prefix[FIND_QUERY_LIMIT] = {0};
    for (size_t index = 1, match = 0; index < count; ++index) {
        while (match && needle[index] != needle[match]) {
            match = prefix[match - 1];
        }
        if (needle[index] == needle[match]) {
            ++match;
        }
        prefix[index] = match;
    }

    if (!find->matches) {
        find->matches = malloc(FIND_MATCH_LIMIT * sizeof(*find->matches));
        if (!find->matches) {
            return false;
        }
    }
    find->count = 0;
    find->current = 0;
    find->truncated = false;
    size_t positions[FIND_QUERY_LIMIT];
    size_t next = 0;
    size_t match = 0;
    for (size_t offset = 0; offset < document->length;) {
        uint32_t point;
        size_t bytes = utf8_decode(document->text + offset, document->length - offset, &point);
        if (!bytes) {
            point = 0xfffd;
            bytes = 1;
        }
        wint_t character = towlower((wint_t)point);
        positions[next] = offset;
        next = (next + 1) % count;
        offset += bytes;
        while (match && character != needle[match]) {
            match = prefix[match - 1];
        }
        if (character == needle[match] && ++match == count) {
            if (find->count == FIND_MATCH_LIMIT) {
                find->truncated = true;
                break;
            }
            find->matches[find->count++] =
                (struct find_match){(uint32_t)positions[next], (uint32_t)offset};
            match = 0;
        }
    }
    memmove(find->query, query, length + 1);
    return true;
}

size_t find_index_at(const struct page_find *find, size_t offset)
{
    size_t low = 0;
    size_t high = find->count;
    while (low < high) {
        size_t mid = low + (high - low) / 2;
        if (find->matches[mid].end <= offset) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return low;
}

void find_free(struct page_find *find)
{
    free(find->matches);
    *find = (struct page_find){0};
}
