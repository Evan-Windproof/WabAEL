#include "url.h"
#include "utils.h"

#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool http_scheme(const char *scheme, size_t length)
{
    return (length == 4 && ascii_equal(scheme, "http", length)) ||
           (length == 5 && ascii_equal(scheme, "https", length));
}

static bool has_control(const char *text)
{
    for (; *text; ++text) {
        unsigned char byte = (unsigned char)*text;
        if (byte < 0x20 || byte == 0x7f) {
            return true;
        }
    }
    return false;
}

static enum url_status finish(CURLU *url, CURLUcode code, char **result)
{
    char *scheme = NULL;
    if (code == CURLUE_OK) {
        code = curl_url_get(url, CURLUPART_SCHEME, &scheme, 0);
    }
    if (code == CURLUE_OK && http_scheme(scheme, strlen(scheme))) {
        code = curl_url_get(url, CURLUPART_URL, result, 0);
        if (code == CURLUE_OK && strlen(*result) > URL_MAX_LENGTH) {
            curl_free(*result);
            *result = NULL;
            code = CURLUE_MALFORMED_INPUT;
        }
    } else if (code == CURLUE_OK) {
        code = CURLUE_UNSUPPORTED_SCHEME;
    }
    curl_free(scheme);
    curl_url_cleanup(url);
    return code == CURLUE_OK ? URL_OK : code == CURLUE_OUT_OF_MEMORY ? URL_NO_MEMORY : URL_INVALID;
}

static bool looks_like_port(const char *colon)
{
    const char *digit = colon + 1;
    const char *end = digit;
    while (*end >= '0' && *end <= '9') {
        ++end;
    }
    return end != digit && (*end == '\0' || *end == '/' || *end == '?' || *end == '#');
}

enum url_status url_from_argument(const char *argument, char **result)
{
    *result = NULL;
    size_t length = strlen(argument);
    if (length == 0 || length > URL_MAX_LENGTH || has_control(argument) ||
        strchr(argument, ' ') || argument[0] == '/') {
        return URL_INVALID;
    }

    const char *colon = strchr(argument, ':');
    const char *delimiter = strpbrk(argument, "/?#");
    bool scheme = colon && (!delimiter || colon < delimiter) && argument[0] != '[';
    if (scheme && !http_scheme(argument, (size_t)(colon - argument)) && looks_like_port(colon)) {
        scheme = false;
    }
    if (scheme && (!http_scheme(argument, (size_t)(colon - argument)) ||
                   strncmp(colon, "://", 3) != 0 || colon[3] == '/')) {
        return URL_INVALID;
    }

    CURLU *url = curl_url();
    if (!url) {
        return URL_NO_MEMORY;
    }
    CURLUcode code = curl_url_set(url, CURLUPART_URL, argument,
                                 scheme ? 0 : CURLU_DEFAULT_SCHEME);
    return finish(url, code, result);
}

enum url_status url_resolve(const char *base, const char *reference, char **result)
{
    *result = NULL;
    while (text_space((unsigned char)*reference)) {
        ++reference;
    }
    size_t length = strlen(reference);
    while (length && text_space((unsigned char)reference[length - 1])) {
        --length;
    }
    if (length > URL_MAX_LENGTH) {
        return URL_INVALID;
    }

    char *trimmed = malloc(length + 1);
    if (!trimmed) {
        return URL_NO_MEMORY;
    }
    memcpy(trimmed, reference, length);
    trimmed[length] = '\0';
    if (has_control(trimmed)) {
        free(trimmed);
        return URL_INVALID;
    }

    CURLU *url = curl_url();
    if (!url) {
        free(trimmed);
        return URL_NO_MEMORY;
    }
    CURLUcode code = curl_url_set(url, CURLUPART_URL, base, 0);
    if (code == CURLUE_OK && length) {
        code = curl_url_set(url, CURLUPART_URL, trimmed, CURLU_URLENCODE);
    }
    free(trimmed);
    return finish(url, code, result);
}
