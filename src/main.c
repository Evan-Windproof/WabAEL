#include "page.h"
#include "profile.h"
#include "search.h"
#include "tui.h"
#include "url.h"
#include "utils.h"

#include "cookies.h"
#include <curl/curl.h>
#include <libxml/parser.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void usage(FILE *output)
{
    fputs("Usage: wabael [--config FILE | --no-config] [--private] [--no-cookies] [--search-url TEMPLATE] [--dump | -d] [URL | --search QUERY]\n"
          "       wabael --help | -h\n"
          "       wabael --version | -v\n"
          "\nWithout a URL, open the home page in an interactive terminal.\n"
          "Use Ctrl+L to enter an address or query. URLs without a scheme use HTTPS.\n"
          "--private disables browsing-data writes, configuration writes, and session restore.\n"
          "--no-cookies disables cookies for this run.\n"
          "--config chooses an INI file; --no-config skips configuration and keybindings.\n"
          "--search-url sets an HTTP(S) search template with {query} in a query value.\n"
          "--dump prints plain text, as when input or output is redirected.\n",
          output);
}

static void diagnostic(const char *error)
{
    fputs("wabael: ", stderr);
    write_safe_text(stderr, error, strlen(error));
    fputc('\n', stderr);
}

static bool dump_url(const char *url)
{
    struct http_response response;
    char error[HTTP_ERROR_SIZE];
    bool success = http_get(url, &response, error);
    if (success) {
        success = page_render(stdout, NULL, &response, error);
        http_response_free(&response);
    }
    if (!success) {
        diagnostic(error);
    }
    return success;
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

    bool no_cookies = false;
    bool dump = false, no_config = false, private_mode = false;
    const char *config_path = NULL;
    const char *argument = NULL;
    const char *query = NULL;
    const char *search_template = NULL;
    for (int index = 1; index < argc; ++index) {
        const char *option = argv[index];
        if (!dump && (strcmp(option, "--dump") == 0 || strcmp(option, "-d") == 0)) {
            dump = true;
        } else if (!private_mode && strcmp(option, "--private") == 0) {
            private_mode = true;
        } else if (!no_cookies && !strcmp(option, "--no-cookies")) {
            no_cookies = true;
        } else if (!no_config && !config_path && strcmp(option, "--no-config") == 0) {
            no_config = true;
        } else if (!config_path && !no_config && strcmp(option, "--config") == 0 && index + 1 < argc) {
            config_path = argv[++index];
        } else if (!search_template && strcmp(option, "--search-url") == 0 && index + 1 < argc) {
            search_template = argv[++index];
        } else if (!argument && !query && strcmp(option, "--search") == 0 && index + 1 < argc) {
            query = argv[++index];
        } else if (!argument && !query && *option != '-') {
            argument = option;
        } else {
            usage(stderr);
            return EXIT_FAILURE;
        }
    }

    bool interactive = !dump && isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    if (!interactive && !argument && !query) {
        usage(stderr);
        return EXIT_FAILURE;
    }
    if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
        diagnostic("unable to initialize libcurl");
        return EXIT_FAILURE;
    }
    xmlInitParser();

    struct browser_profile profile;
    struct search_provider validation = search_default;
    const char *error = NULL;
    char *url = NULL;
    if (search_template && !search_set_provider(&validation, search_template)) {
        error = "invalid search URL template";
    } else if (!profile_init(&profile, config_path, no_config, private_mode, search_template)) {
        error = "invalid configuration path";
    } else if (query) {
        search_url(&profile.provider, query, &url, &error);
    } else if (argument) {
        if (internal_route(argument) && strlen(argument) <= URL_MAX_LENGTH) {
            url = copy_string(argument);
            if (!url) {
                error = "unable to allocate URL";
            }
        } else {
            enum url_status status = url_from_argument(argument, &url);
            if (status != URL_OK) {
                error = status == URL_INVALID ? "invalid HTTP or HTTPS URL" : "unable to allocate URL";
            }
        }
    }

    if (!error && no_cookies) {
        profile.no_cookies = true;
        cookies_configure(false);
    }
    if (url && !internal_route(url) && strchr(url, '@')) {
        char *clean = profile_url(url, true);
        secure_free(url);
        url = clean;
        if (!url) error = "invalid HTTP or HTTPS URL";
    }
    bool success = false;
    if (error) {
        diagnostic(error);
    } else if (interactive) {
        success = tui_run(url, &profile);
    } else if (internal_route(url)) {
        struct local_view local = {0};
        struct browser_page *page = internal_build(url, &profile, &local, 0, 0);
        if (page) {
            success = fwrite(page->document.text, 1, page->document.length, stdout) ==
                      page->document.length;
        } else {
            diagnostic("unable to build local page");
        }
        page_free(page);
    } else {
        success = dump_url(url);
    }
    if (fflush(stdout) == EOF && success) {
        diagnostic("unable to write output");
        success = false;
    }

    free(url);
    xmlCleanupParser();
    cookies_shutdown();
    curl_global_cleanup();
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
