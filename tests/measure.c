#define _POSIX_C_SOURCE 200809L
#include "html.h"
#include "layout.h"
#include "profile.h"

#include <curl/curl.h>
#include <stdio.h>
#include <time.h>

static double milliseconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec * 1000 + (double)now.tv_nsec / 1000000;
}

/* The Python driver supplies the document and an isolated fixture profile. */
int main(void)
{
    static unsigned char body[200000];
    const char *url = "https://example.org/";
    size_t length = fread(body, 1, sizeof(body), stdin);
    if (!length || length == sizeof(body) || curl_global_init(CURL_GLOBAL_DEFAULT)) return 1;
    layout_locale();
    for (int sample = 0; sample <= 15; ++sample) {
        struct html_document doc = {0};
        struct rendered_page page = {0};
        struct text_layout layout = {0};
        struct browser_profile profile;
        struct local_records bookmarks = {0}, visits = {0};
        double a = milliseconds();
        if (!html_parse(body, length, "text/html; charset=UTF-8", url, &doc)) return 1;
        double b = milliseconds();
        if (!render_html(NULL, &page, &doc, url)) return 1;
        double c = milliseconds();
        if (!layout_reflow(&layout, &page, 80)) return 1;
        double d = milliseconds();
        if (!profile_init(&profile, NULL, false, false, NULL) || !profile.config.save_history) return 1;
        double e = milliseconds();
        if (!records_load(&profile, BOOKMARKS, &bookmarks) || bookmarks.count != 100 ||
            !records_load(&profile, VISITS, &visits) || visits.count != 100) return 1;
        double f = milliseconds();
        if (sample) printf("%.6f %.6f %.6f %.6f %.6f\n", b-a, c-b, d-c, e-d, f-e);
        records_free(&visits);
        records_free(&bookmarks);
        layout_free(&layout);
        rendered_page_free(&page);
        html_document_free(&doc);
    }
    curl_global_cleanup();
    return 0;
}
