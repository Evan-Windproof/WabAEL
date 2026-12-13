#include "html.h"
#include "http.h"
#include "render.h"
#include "tui.h"
#include "url.h"
#include "utils.h"

#include <curl/curl.h>
#include <libxml/parser.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void usage(FILE *output)
{
    fputs("Usage: wabael [--dump | -d] <URL>\n"
          "       wabael --help | -h\n"
          "       wabael --version | -v\n"
          "\nRead one HTTP or HTTPS page. URLs without a scheme use HTTPS.\n"
          "Use --dump to print plain text, as when input or output is redirected.\n",
          output);
}

static bool media_type_is(const char *header, const char *type)
{
    while (text_space((unsigned char)*header)) {
        ++header;
    }
    size_t length = strcspn(header, ";");
    while (length && text_space((unsigned char)header[length - 1])) {
        --length;
    }
    return length == strlen(type) && ascii_equal(header, type, length);
}

static bool display(FILE *output, struct rendered_page *page, const struct http_response *response)
{
    if (media_type_is(response->content_type, "text/plain")) {
        if (render_plain(output, page, response->body, response->length)) {
            return true;
        }
        fputs("wabael: unable to write output\n", stderr);
        return false;
    }

    if (media_type_is(response->content_type, "text/html") ||
        media_type_is(response->content_type, "application/xhtml+xml")) {
        struct html_document document;
        if (!html_parse(response->body, response->length, response->content_type, response->url,
                        &document)) {
            fputs("wabael: unable to parse HTML document\n", stderr);
            return false;
        }
        bool rendered = render_html(output, page, &document, response->url);
        html_document_free(&document);
        if (!rendered) {
            fputs("wabael: unable to render HTML document\n", stderr);
        }
        return rendered;
    }

    if (!response->length && !*response->content_type) {
        return true;
    }

    fputs("wabael: unsupported response type", stderr);
    if (*response->content_type) {
        fputs(": ", stderr);
        write_safe_text(stderr, response->content_type, strlen(response->content_type));
    } else {
        fputs(" (missing Content-Type)", stderr);
    }
    fputc('\n', stderr);
    return false;
}

int main(int argc, char **argv)
{
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        usage(stdout);
        return EXIT_SUCCESS;
    }
    if (argc == 2 && (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-v") == 0)) {
        puts("WabAEL " WABAEL_VERSION);
        return EXIT_SUCCESS;
    }
    bool dump = argc == 3 && (strcmp(argv[1], "--dump") == 0 || strcmp(argv[1], "-d") == 0);
    if ((!dump && argc != 2) || argv[dump ? 2 : 1][0] == '-') {
        usage(stderr);
        return EXIT_FAILURE;
    }

    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        fputs("wabael: unable to initialize libcurl\n", stderr);
        return EXIT_FAILURE;
    }
    xmlInitParser();

    char *url;
    enum url_status status = url_from_argument(argv[dump ? 2 : 1], &url);
    bool success = false;
    if (status == URL_OK) {
        struct http_response response;
        if (http_get(url, &response)) {
            if (!dump && isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)) {
                struct rendered_page page = {0};
                if (display(NULL, &page, &response)) {
                    free(response.body);
                    response.body = NULL;
                    success = tui_run(&page, &response);
                }
                rendered_page_free(&page);
            } else {
                success = display(stdout, NULL, &response);
            }
            http_response_free(&response);
        }
        curl_free(url);
    } else {
        fputs(status == URL_INVALID ? "wabael: invalid HTTP or HTTPS URL\n" :
              "wabael: unable to allocate URL\n", stderr);
    }
    if (fflush(stdout) == EOF && success) {
        fputs("wabael: unable to write output\n", stderr);
        success = false;
    }

    xmlCleanupParser();
    curl_global_cleanup();
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
