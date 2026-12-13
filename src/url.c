#include "url.h"
#include "utils.h"

#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>

static bool http_scheme(const char *scheme, size_t length)
{
    return (length == 4 && ascii_equal(scheme, "http", length)) ||
           (length == 5 && ascii_equal(scheme, "https", length));
}

static bool has_control(const char *text)
{
    const unsigned char *cursor = (const unsigned char *)text;
    size_t remaining = strlen(text);
    while (remaining) {
        uint32_t point;
        size_t length = utf8_decode(cursor, remaining, &point);
        if (!length || point < 0x20 || (point >= 0x7f && point <= 0x9f) || bidi_control(point)) {
            return true;
        }
        cursor += length;
        remaining -= length;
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
        char *normalized = NULL;
        code = curl_url_get(url, CURLUPART_URL, &normalized, 0);
        if (code == CURLUE_OK) {
            if (strlen(normalized) > URL_MAX_LENGTH) {
                code = CURLUE_MALFORMED_INPUT;
            } else if (!(*result = copy_string(normalized))) {
                code = CURLUE_OUT_OF_MEMORY;
            }
        }
        curl_free(normalized);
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

/* Older libcurl versions drop the filename when resolving a fragment-only URL. */
static CURLUcode resolve_fragment(CURLU *url, const char *fragment, size_t length)
{
    if (!length) {
        return curl_url_set(url, CURLUPART_FRAGMENT, NULL, 0);
    }
    /* Encode spaces and UTF-8 bytes while preserving existing percent escapes. */
    static const char hex[] = "0123456789abcdef";
    char *encoded = malloc(length * 3 + 1);
    if (!encoded) {
        return CURLUE_OUT_OF_MEMORY;
    }
    char *output = encoded;
    for (size_t index = 0; index < length; ++index) {
        unsigned char byte = (unsigned char)fragment[index];
        if (byte == ' ' || byte >= 0x80) {
            *output++ = '%';
            *output++ = hex[byte >> 4];
            *output++ = hex[byte & 0x0f];
        } else {
            *output++ = fragment[index];
        }
    }
    *output = '\0';
    CURLUcode code = curl_url_set(url, CURLUPART_FRAGMENT, encoded, 0);
    free(encoded);
    return code;
}

enum url_status url_resolve(const char *base, const char *reference, char **result)
{
    *result = NULL;
    if (strlen(base) > URL_MAX_LENGTH || has_control(base)) return URL_INVALID;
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
    const char *colon = memchr(reference, ':', length);
    if (colon && (size_t)(colon - reference) < strcspn(reference, "/?#") &&
        !http_scheme(reference, (size_t)(colon - reference))) {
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
        code = trimmed[0] == '#' ? resolve_fragment(url, trimmed + 1, length - 1)
                                : curl_url_set(url, CURLUPART_URL, trimmed, CURLU_URLENCODE);
    }
    bool empty_fragment = length && trimmed[length - 1] == '#' &&
                          strchr(trimmed, '#') == trimmed + length - 1;
    free(trimmed);
    enum url_status status = finish(url, code, result);
    if (status == URL_OK && empty_fragment && !strchr(*result, '#')) {
        size_t used = strlen(*result);
        char *expanded = used < URL_MAX_LENGTH ? malloc(used + 2) : NULL;
        if (expanded) {
            memcpy(expanded, *result, used);
            expanded[used] = '#';
            expanded[used + 1] = '\0';
        }
        free(*result);
        *result = expanded;
        status = expanded ? URL_OK : used < URL_MAX_LENGTH ? URL_NO_MEMORY : URL_INVALID;
    }
    return status;
}

static char *document_key(const char *text)
{
    CURLU *url = curl_url();
    if (!url) {
        return NULL;
    }
    char *host = NULL;
    char *key = NULL;
    if (curl_url_set(url, CURLUPART_URL, text, 0) == CURLUE_OK &&
        curl_url_get(url, CURLUPART_HOST, &host, 0) == CURLUE_OK) {
        for (char *byte = host; *byte; ++byte) {
            if (*byte >= 'A' && *byte <= 'Z') {
                *byte += 'a' - 'A';
            }
        }
        if (curl_url_set(url, CURLUPART_HOST, host, 0) == CURLUE_OK &&
            curl_url_set(url, CURLUPART_FRAGMENT, NULL, 0) == CURLUE_OK) {
            curl_url_get(url, CURLUPART_URL, &key, CURLU_NO_DEFAULT_PORT);
        }
    }
    curl_free(host);
    curl_url_cleanup(url);
    return key;
}

bool url_same_document(const char *left, const char *right)
{
    char *a = document_key(left);
    char *b = document_key(right);
    bool equal = a && b && strcmp(a, b) == 0;
    curl_free(a);
    curl_free(b);
    return equal;
}

bool url_https(const char *url)
{
    CURLU *parsed = curl_url();
    char *scheme = NULL;
    bool secure = parsed && curl_url_set(parsed, CURLUPART_URL, url, 0) == CURLUE_OK &&
                  curl_url_get(parsed, CURLUPART_SCHEME, &scheme, 0) == CURLUE_OK &&
                  strlen(scheme) == 5 && ascii_equal(scheme, "https", 5);
    curl_free(scheme);
    curl_url_cleanup(parsed);
    return secure;
}

static bool origin_part(CURLU *a, CURLU *b, CURLUPart part, unsigned flags)
{
    char *left = NULL, *right = NULL;
    bool same = curl_url_get(a, part, &left, flags) == CURLUE_OK &&
                curl_url_get(b, part, &right, flags) == CURLUE_OK &&
                strlen(left) == strlen(right) && ascii_equal(left, right, strlen(left));
    curl_free(left);
    curl_free(right);
    return same;
}

bool url_same_origin(const char *left, const char *right)
{
    CURLU *a = curl_url();
    CURLU *b = curl_url();
    bool same = a && b && curl_url_set(a, CURLUPART_URL, left, 0) == CURLUE_OK &&
                curl_url_set(b, CURLUPART_URL, right, 0) == CURLUE_OK &&
                origin_part(a, b, CURLUPART_SCHEME, 0) &&
                origin_part(a, b, CURLUPART_HOST, 0) &&
                origin_part(a, b, CURLUPART_PORT, CURLU_DEFAULT_PORT);
    curl_url_cleanup(a);
    curl_url_cleanup(b);
    return same;
}
