#include "search.h"
#include "profile.h"
#include "url.h"
#include "utils.h"

#include <arpa/inet.h>
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>

static const char placeholder[] = "{query}";

const struct search_provider search_default = {
    "DuckDuckGo Lite", "https://lite.duckduckgo.com/lite/?q={query}"
};

static bool absolute_http(const char *url)
{
    size_t length = strlen(url);
    return (length >= 7 && ascii_equal(url, "http://", 7)) ||
           (length >= 8 && ascii_equal(url, "https://", 8));
}

static bool build_url(const char *url_template, const char *value, char **url)
{
    const char *token = strstr(url_template, placeholder);
    size_t prefix = (size_t)(token - url_template);
    const char *suffix = token + sizeof(placeholder) - 1;
    size_t value_length = strlen(value);
    size_t length = prefix + value_length + strlen(suffix);
    if (length > URL_MAX_LENGTH) {
        return false;
    }
    char *expanded = malloc(length + 1);
    if (!expanded) {
        return false;
    }
    memcpy(expanded, url_template, prefix);
    memcpy(expanded + prefix, value, value_length);
    strcpy(expanded + prefix + value_length, suffix);
    enum url_status status = url_from_argument(expanded, url);
    free(expanded);
    return status == URL_OK;
}

bool search_set_provider(struct search_provider *provider, const char *url_template)
{
    const char *token = strstr(url_template, placeholder);
    const char *query = strchr(url_template, '?');
    if (strlen(url_template) > URL_MAX_LENGTH || !absolute_http(url_template) ||
        !token || !query || token < query || strchr(url_template, '#') ||
        strpbrk(url_template, "{}") != token ||
        strpbrk(token + sizeof(placeholder) - 1, "{}")) {
        return false;
    }

    /* A percent-encoded value may only replace bytes after a query parameter's '='. */
    const char *equals = NULL;
    for (const char *byte = query + 1; byte < token; ++byte) {
        if (*byte == '&' || *byte == ';') {
            equals = NULL;
        } else if (*byte == '=') {
            equals = byte;
        }
    }
    if (!equals) {
        return false;
    }

    char *probe = NULL;
    if (!build_url(url_template, "test", &probe)) {
        return false;
    }
    char *clean = profile_url(probe, false);
    secure_free(probe);
    if (!clean) return false;
    free(clean);
    *provider = (struct search_provider){"Custom search", url_template};
    return true;
}

static char *trimmed(const char *text)
{
    while (text_space((unsigned char)*text)) {
        ++text;
    }
    size_t length = strlen(text);
    while (length && text_space((unsigned char)text[length - 1])) {
        --length;
    }
    char *copy = malloc(length + 1);
    if (copy) {
        memcpy(copy, text, length);
        copy[length] = '\0';
    }
    return copy;
}

bool search_url(const struct search_provider *provider, const char *query, char **url,
                const char **error)
{
    *url = NULL;
    if (strlen(query) > URL_MAX_LENGTH || !utf8_valid((const unsigned char *)query, strlen(query))) {
        *error = "Invalid or oversized search query";
        return false;
    }

    char *words = trimmed(query);
    if (!words) {
        *error = "Unable to allocate search query";
        return false;
    }
    if (!*words) {
        free(words);
        *error = "Enter a search query";
        return false;
    }
    for (const unsigned char *byte = (const unsigned char *)words; *byte; ++byte) {
        if (*byte < 0x20 || *byte == 0x7f) {
            free(words);
            *error = "Invalid search query";
            return false;
        }
    }
    char *encoded = curl_easy_escape(NULL, words, 0);
    free(words);
    bool success = encoded && build_url(provider->url_template, encoded, url);
    curl_free(encoded);
    if (!success) {
        *error = "Unable to build search URL within limits";
    }
    return success;
}

static bool network_host(const char *text, size_t length)
{
    if (length == 9 && ascii_equal(text, "localhost", length)) {
        return true;
    }
    if (length > 2 && text[0] == '[' && text[length - 1] == ']' && length <= INET6_ADDRSTRLEN + 1) {
        char ipv6[INET6_ADDRSTRLEN];
        struct in6_addr address;
        memcpy(ipv6, text + 1, length - 2);
        ipv6[length - 2] = '\0';
        return inet_pton(AF_INET6, ipv6, &address) == 1;
    }

    bool dot = false;
    bool label = false;
    bool numeric = true;
    for (size_t index = 0; index < length; ++index) {
        unsigned char byte = (unsigned char)text[index];
        if (byte == '.') {
            if (!label || text[index - 1] == '-') {
                return false;
            }
            dot = true;
            label = false;
        } else if ((byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
                   (byte >= '0' && byte <= '9') || byte >= 0x80 || (byte == '-' && label)) {
            label = true;
            if (byte < '0' || byte > '9') {
                numeric = false;
            }
        } else {
            return false;
        }
    }
    if (numeric && dot) {
        char ipv4[INET_ADDRSTRLEN];
        struct in_addr address;
        if (length < sizeof(ipv4)) {
            memcpy(ipv4, text, length);
            ipv4[length] = '\0';
            if (inet_pton(AF_INET, ipv4, &address) == 1) {
                return true;
            }
        }
        return false;
    }
    return dot && (text[length - 1] == '.' || (label && text[length - 1] != '-'));
}

bool address_url(const struct search_provider *provider, const char *input, char **url,
                 const char **error)
{
    *url = NULL;
    if (strlen(input) > URL_MAX_LENGTH) {
        *error = "Address exceeds the input limit";
        return false;
    }
    char *text = trimmed(input);
    if (!text) {
        *error = "Unable to allocate address";
        return false;
    }

    bool success = false;
    if (!*text) {
        *error = "Enter an address or search query";
    } else if (text[0] == '?' && text[1] == ' ') {
        success = search_url(provider, text + 2, url, error);
    } else if (absolute_http(text)) {
        success = url_from_argument(text, url) == URL_OK;
        if (!success) {
            *error = "Invalid HTTP or HTTPS address";
        }
    } else {
        const char *authority_end = text;
        if (*text == '[') {
            const char *close = strchr(text, ']');
            authority_end = close ? close + 1 : text + strlen(text);
        } else {
            authority_end += strcspn(text, ":/?# \t");
        }
        size_t host_length = (size_t)(authority_end - text);
        bool host = network_host(text, host_length);
        bool bad_ipv4 = !host && host_length && strspn(text, "0123456789.") == host_length &&
                        memchr(text, '.', host_length);
        const char *colon = strchr(text, ':');
        bool explicit_scheme = colon && (size_t)(colon - text) < strcspn(text, "/?# \t");
        bool port = *authority_end == ':' && authority_end[1] >= '0' && authority_end[1] <= '9';
        if (bad_ipv4) {
            *error = "Invalid IPv4 address";
        } else if (strstr(text, "://") || (explicit_scheme && !(host && port))) {
            *error = "Unsupported URL scheme";
        } else if (host || *text == '[') {
            success = url_from_argument(text, url) == URL_OK;
            if (!success) {
                *error = "Invalid network address";
            }
        } else {
            success = search_url(provider, text, url, error);
        }
    }
    free(text);
    return success;
}
