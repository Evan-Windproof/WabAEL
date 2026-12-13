#include "http.h"
#include "utils.h"

#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct body_buffer {
    struct http_response *response;
    size_t capacity;
    const char *error;
};

static size_t receive_body(char *data, size_t size, size_t count, void *context)
{
    struct body_buffer *buffer = context;
    struct http_response *response = buffer->response;
    size_t remaining = HTTP_MAX_BODY - response->length;
    if (size && count > remaining / size) {
        buffer->error = "response body exceeds the 8 MiB limit";
        return 0;
    }

    size_t received = size * count;
    size_t needed = response->length + received + 1;
    if (needed > buffer->capacity) {
        size_t capacity = buffer->capacity ? buffer->capacity : 4096;
        while (capacity < needed) {
            capacity *= 2;
        }
        if (capacity > HTTP_MAX_BODY + 1u) {
            capacity = HTTP_MAX_BODY + 1u;
        }
        unsigned char *body = realloc(response->body, capacity);
        if (!body) {
            buffer->error = "unable to allocate response buffer";
            return 0;
        }
        response->body = body;
        buffer->capacity = capacity;
    }

    memcpy(response->body + response->length, data, received);
    response->length += received;
    response->body[response->length] = '\0';
    return received;
}

static char *copy_string(const char *value)
{
    size_t length = strlen(value) + 1;
    char *copy = malloc(length);
    if (copy) {
        memcpy(copy, value, length);
    }
    return copy;
}

static CURLcode configure(CURL *curl, const char *url, struct body_buffer *buffer)
{
#define SET(option, value) do {                         \
        CURLcode code = curl_easy_setopt(curl, option, value); \
        if (code != CURLE_OK) {                         \
            return code;                                \
        }                                               \
    } while (0)

    SET(CURLOPT_URL, url);
    SET(CURLOPT_HTTPGET, 1L);
#if LIBCURL_VERSION_NUM >= 0x075500
    SET(CURLOPT_PROTOCOLS_STR, "http,https");
    SET(CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
#else
    SET(CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
    SET(CURLOPT_REDIR_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
    SET(CURLOPT_FOLLOWLOCATION, 1L);
    SET(CURLOPT_MAXREDIRS, 10L);
    SET(CURLOPT_SSL_VERIFYPEER, 1L);
    SET(CURLOPT_SSL_VERIFYHOST, 2L);
    SET(CURLOPT_CONNECTTIMEOUT, 10L);
    SET(CURLOPT_TIMEOUT, 30L);
    SET(CURLOPT_NOSIGNAL, 1L);
    SET(CURLOPT_ACCEPT_ENCODING, "");
    SET(CURLOPT_USERAGENT, "WabAEL/" WABAEL_VERSION);
    SET(CURLOPT_WRITEFUNCTION, receive_body);
    SET(CURLOPT_WRITEDATA, buffer);
#undef SET
    return CURLE_OK;
}

static bool get_metadata(CURL *curl, struct http_response *response)
{
    char *url = NULL;
    char *content_type = NULL;
    if (curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &url) != CURLE_OK || !url ||
        curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &content_type) != CURLE_OK) {
        fputs("wabael: unable to read response metadata\n", stderr);
        return false;
    }

    response->https = strlen(url) >= 8 && ascii_equal(url, "https://", 8);
    response->url = copy_string(url);
    response->content_type = copy_string(content_type ? content_type : "");
    if (!response->url || !response->content_type) {
        fputs("wabael: unable to allocate response metadata\n", stderr);
        return false;
    }
    return true;
}

bool http_get(const char *url, struct http_response *response)
{
    *response = (struct http_response){0};
    CURL *curl = curl_easy_init();
    if (!curl) {
        fputs("wabael: unable to initialize HTTP request\n", stderr);
        return false;
    }

    struct body_buffer buffer = {.response = response};
    CURLcode code = configure(curl, url, &buffer);
    if (code == CURLE_OK) {
        code = curl_easy_perform(curl);
    }

    long status = 0;
    bool success = false;
    if (code != CURLE_OK) {
        fprintf(stderr, "wabael: %s\n", buffer.error ? buffer.error : curl_easy_strerror(code));
    } else if (curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK) {
        fputs("wabael: unable to read HTTP status\n", stderr);
    } else if (status < 200 || status >= 300) {
        fprintf(stderr, "wabael: HTTP status %ld\n", status);
    } else {
        response->status = status;
        success = get_metadata(curl, response);
    }
    curl_easy_cleanup(curl);
    if (!success) {
        http_response_free(response);
    }
    return success;
}

void http_response_free(struct http_response *response)
{
    free(response->body);
    free(response->url);
    free(response->content_type);
    *response = (struct http_response){0};
}
