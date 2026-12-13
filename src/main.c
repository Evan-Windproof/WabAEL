#include "page.h"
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
          "\nBrowse HTTP or HTTPS pages. URLs without a scheme use HTTPS.\n"
          "Use --dump to print plain text, as when input or output is redirected.\n",
          output);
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
        if (!dump && isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)) {
            success = tui_run(url);
        } else {
            struct http_response response;
            char error[HTTP_ERROR_SIZE];
            if (http_get(url, &response, error)) {
                success = page_render(stdout, NULL, &response, error);
                http_response_free(&response);
            }
            if (!success) {
                fputs("wabael: ", stderr);
                write_safe_text(stderr, error, strlen(error));
                fputc('\n', stderr);
            }
        }
        free(url);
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
