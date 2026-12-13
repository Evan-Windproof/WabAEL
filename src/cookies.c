#include "cookies.h"
#include "utils.h"

#include <string.h>

#define COOKIE_COUNT_LIMIT 512u
#define COOKIE_BYTES_LIMIT (256u * 1024u)

static CURLSH *shared;
static CURL *keeper;
static bool enabled;
static uint64_t generation;

void cookies_configure(bool requested)
{
    if (enabled && !requested) {
        cookies_clear();
    } else if (enabled != requested) {
        cookies_changed();
    }
    enabled = requested;
}

bool cookies_available(void)
{
#ifdef CURL_VERSION_PSL
    return enabled && (curl_version_info(CURLVERSION_NOW)->features & CURL_VERSION_PSL);
#else
    return false;
#endif
}

CURLSH *cookies_share(void)
{
    if (!cookies_available()) {
        return NULL;
    }
    if (!shared) {
        shared = curl_share_init();
        keeper = curl_easy_init();
        if (!shared || !keeper || curl_share_setopt(shared, CURLSHOPT_SHARE, CURL_LOCK_DATA_COOKIE) ||
            curl_easy_setopt(keeper, CURLOPT_SHARE, shared) ||
            curl_easy_setopt(keeper, CURLOPT_COOKIEFILE, "")) {
            cookies_shutdown();
        }
    }
    return shared;
}

void cookies_changed(void)
{
    ++generation;
}

uint64_t cookies_generation(void)
{
    return generation;
}

bool cookies_clear(void)
{
    if (keeper && curl_easy_setopt(keeper, CURLOPT_COOKIELIST, "ALL") != CURLE_OK) {
        return false;
    }
    cookies_changed();
    return true;
}

static size_t measure(size_t *bytes)
{
    struct curl_slist *list = NULL;
    *bytes = 0;
    if (!keeper) {
        return 0;
    }
    if (curl_easy_getinfo(keeper, CURLINFO_COOKIELIST, &list) != CURLE_OK) {
        return SIZE_MAX;
    }
    size_t count = 0;
    for (const struct curl_slist *item = list; item; item = item->next) {
        *bytes += strlen(item->data) + 1;
        ++count;
    }
    for (struct curl_slist *item = list; item; item = item->next) {
        secure_clear(item->data, strlen(item->data));
    }
    curl_slist_free_all(list);
    return count;
}

size_t cookies_count(void)
{
    size_t bytes;
    size_t count = measure(&bytes);
    return count == SIZE_MAX ? 0 : count;
}

void cookies_check_limits(void)
{
    size_t bytes;
    size_t count = measure(&bytes);
    if (count > COOKIE_COUNT_LIMIT || bytes > COOKIE_BYTES_LIMIT) {
        cookies_clear();
    }
}

void cookies_shutdown(void)
{
    curl_easy_cleanup(keeper);
    keeper = NULL;
    if (shared) {
        curl_share_cleanup(shared);
        shared = NULL;
    }
}
