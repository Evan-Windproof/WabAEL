#include "find.h"
#include "input.h"
#include "layout.h"
#include "search.h"
#include "tabs.h"
#include "utils.h"

#include <assert.h>
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>

static void expect_address(const struct search_provider *provider, const char *value,
                           const char *expected)
{
    const char *error = NULL;
    char *url = NULL;
    assert(address_url(provider, value, &url, &error));
    assert(!strcmp(url, expected));
    free(url);
}

static void search_checks(void)
{
    struct search_provider provider;
    assert(search_set_provider(&provider, "https://search.example/search?q={query}&lang=en"));
    expect_address(&provider, "example.com", "https://example.com/");
    expect_address(&provider, "https://example.com?a=b", "https://example.com/?a=b");
    expect_address(&provider, "localhost:8080", "https://localhost:8080/");
    expect_address(&provider, "http://localhost:8080", "http://localhost:8080/");
    expect_address(&provider, "127.0.0.1:8080", "https://127.0.0.1:8080/");
    expect_address(&provider, "[::1]:8080", "https://[::1]:8080/");
    expect_address(&provider, "? example.com",
                   "https://search.example/search?q=example.com&lang=en");
    expect_address(&provider, "中文 +&?#%",
                   "https://search.example/search?q=%E4%B8%AD%E6%96%87%20%2B%26%3F%23%25&lang=en");
    expect_address(&search_default, "operating system development",
                   "https://lite.duckduckgo.com/lite/?q=operating%20system%20development");

    char *url = NULL;
    const char *error;
    assert(!address_url(&provider, " ", &url, &error));
    assert(!address_url(&provider, "file:///etc/hosts", &url, &error));
    assert(!address_url(&provider, "wabael://home", &url, &error));
    assert(!address_url(&provider, "mailto:test@example.com", &url, &error));
    assert(!address_url(&provider, "999.0.0.1:55", &url, &error));
    assert(!address_url(&provider, "https://bad host", &url, &error));
    assert(!address_url(&provider, "localhost:99999", &url, &error));
    assert(!search_set_provider(&provider, "https://{query}.example/?q=test"));
    assert(!search_set_provider(&provider, "https://search.example/{query}"));
    assert(!search_set_provider(&provider, "https://search.example/?{query}=value"));
    assert(!search_set_provider(&provider, "https://search.example/?q={query}&q={query}"));
    assert(!search_set_provider(&provider, "file:///tmp/?q={query}"));
}

static void input_checks(void)
{
    struct text_input input;
    input_set(&input, "日本 語");
    input_move(&input, false);
    input_delete(&input, false);
    assert(input_insert(&input, L'字', INPUT_LIMIT));
    assert(!strcmp(input.text, "日本 字"));
    input_delete_word(&input);
    assert(!strcmp(input.text, "日本 "));
    input_delete_word(&input);
    assert(!input.length && !input.cursor);
    for (size_t index = 0; index < INPUT_LIMIT / 3; ++index) {
        assert(input_insert(&input, L'中', INPUT_LIMIT));
    }
    assert(!input_insert(&input, L'字', INPUT_LIMIT));
    assert(!input_insert(&input, L'\x1b', INPUT_LIMIT));
    assert(utf8_valid((const unsigned char *)input.text, input.length));
}

static void paste_checks(void)
{
    struct text_input input;
    struct paste_input paste = {0};
    input_set(&input, "");
    input_paste_byte(&input, &paste, 0xe4, 4);
    input_paste_byte(&input, &paste, 0xb8, 4);
    assert(input.length == 0);
    input_paste_byte(&input, &paste, 0xad, 4);
    assert(!strcmp(input.text, "中"));
    input_paste_byte(&input, &paste, 0xe4, 4);
    input_paste_byte(&input, &paste, 0xb8, 4);
    input_paste_byte(&input, &paste, 0xad, 4);
    input_paste_byte(&input, &paste, 'x', 4);
    assert(paste.full && !strcmp(input.text, "中"));

    paste = (struct paste_input){0};
    input_set(&input, "");
    const unsigned char data[] = {0xe4, 'a', 0xad, 0x1b, 0xc2, 0x9b, '\t', 'b'};
    for (size_t index = 0; index < sizeof(data); ++index) {
        input_paste_byte(&input, &paste, data[index], INPUT_LIMIT);
    }
    assert(!strcmp(input.text, "a b"));
}

static void find_checks(void)
{
    const char *text = "X Operating SYSTEM development 中文 operating system development 中文";
    struct rendered_page document = {.text = (unsigned char *)text, .length = strlen(text)};
    struct page_find find = {0};
    assert(find_text(&find, &document, "operating system development"));
    assert(find.count == 2 && find.matches[0].start == 2);
    assert(find_index_at(&find, find.matches[0].end) == 1);
    assert(find_text(&find, &document, "中文"));
    assert(find.count == 2);
    assert(find_text(&find, &document, "missing"));
    assert(!find.count);
    assert(find_text(&find, &document, ""));
    find_free(&find);
}

static void boundary_checks(void)
{
    uint32_t point;
    assert(!utf8_decode(NULL, 0, &point));
    struct text_input input;
    input_set(&input, "中文\u202Ereport\u2069");
    assert(!strcmp(input.text, "中文report"));
    assert(!input_insert(&input, L'\u200e', INPUT_LIMIT));
    char *url = NULL;
    assert(url_from_argument("https://example.org/\u202Efile", &url) == URL_INVALID);
    const char *base = "https://example.org/pages/index.html?q=one%20two#old";
    assert(url_resolve(base, " #new part%20two ", &url) == URL_OK);
    assert(!strcmp(url, "https://example.org/pages/index.html?q=one%20two#new%20part%20two"));
    free(url);
    assert(url_resolve(base, "#", &url) == URL_OK);
    assert(!strcmp(url, "https://example.org/pages/index.html?q=one%20two#"));
    free(url);
    assert(!url_https("https://"));
    assert(url_https("HTTPS://example.org"));
    struct browser_config config;
    config_defaults(&config);
    assert(!config_set(&config, CFG_HOME, "https://user:pass@example.org"));
    assert(!config_set(&config, CFG_SEARCH, "https://user:pass@example.org/?q={query}"));
    struct form_submission submission;
    char error[HTTP_ERROR_SIZE];
    assert(!form_prepare(NULL, 0, "", &submission, error));
    char path[STORAGE_PATH];
    assert(config_set(&config, CFG_DOWNLOAD_DIR, "/tmp"));
    assert(download_path(&config, "https://example.org/report", "attachment; filename*=UTF-8''%E2%80%AEfile", path));
    assert(!strcmp(path, "/tmp/report"));
}

static void tabs_checks(void)
{
    struct browser_tabs tabs = {.width = 80, .store.provider = &search_default};
    assert(tabs_new(&tabs, NULL));
    uint64_t first = tabs_current(&tabs)->nav.tab_id;
    assert(navigation_is_home(&tabs_current(&tabs)->nav));
    for (size_t index = 1; index < TAB_LIMIT; ++index) {
        assert(tabs_new(&tabs, NULL));
        assert(tabs.store.cache.count <= CACHE_PAGES);
        assert(tabs.store.cache.bytes <= CACHE_BYTES);
        assert(tabs.store.cache.bytes + tabs.store.active_bytes + FIND_RESERVE <= RESIDENT_BYTES);
    }
    assert(!tabs_new(&tabs, NULL));
    tabs_switch(&tabs, 0);
    assert(tabs_current(&tabs)->nav.tab_id == first);
    assert(tabs_current(&tabs)->nav.page && navigation_is_home(&tabs_current(&tabs)->nav));
    while (tabs.count > 1) {
        tabs_close(&tabs);
    }
    uint64_t last = tabs_current(&tabs)->nav.tab_id;
    tabs_close(&tabs);
    assert(tabs.count == 1 && tabs_current(&tabs)->nav.tab_id != last);
    assert(!tabs.store.loading_tab);
    tabs_free(&tabs);
    assert(!tabs.store.cache.bytes && !tabs.store.active_bytes);
}

int main(void)
{
    layout_locale();
    assert(curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK);
    boundary_checks();
    search_checks();
    input_checks();
    paste_checks();
    find_checks();
    tabs_checks();
    curl_global_cleanup();
    puts("Address, search provider, UTF-8 input, find, and tab resource tests passed.");
    return 0;
}
