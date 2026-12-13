#include "http.h"
#include "utils.h"
#include "url.h"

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

static long connect_timeout = 10;
static long request_timeout = 30;
static long max_redirects = 10;

void http_configure_limits(long connect, long request, long redirects)
{
    connect_timeout = connect >= 1 && connect <= 10 ? connect : 10;
    request_timeout = request >= 1 && request <= 30 ? request : 30;
    max_redirects = redirects >= 0 && redirects <= 10 ? redirects : 10;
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
    SET(CURLOPT_MAXREDIRS, max_redirects);
    SET(CURLOPT_SSL_VERIFYPEER, 1L);
    SET(CURLOPT_SSL_VERIFYHOST, 2L);
    SET(CURLOPT_CONNECTTIMEOUT, connect_timeout);
    SET(CURLOPT_TIMEOUT, request_timeout);
    SET(CURLOPT_NOSIGNAL, 1L);
    SET(CURLOPT_ACCEPT_ENCODING, "");
    SET(CURLOPT_USERAGENT, "WabAEL/" WABAEL_VERSION);
    SET(CURLOPT_WRITEFUNCTION, receive_body);
    SET(CURLOPT_WRITEDATA, buffer);
#undef SET
    return CURLE_OK;
}

static bool complete(CURL *curl, CURLcode code, struct body_buffer *buffer,
                     char error[HTTP_ERROR_SIZE])
{
    struct http_response *response = buffer->response;
    char *url = NULL;
    char *content_type = NULL;
    if (code != CURLE_OK) {
        snprintf(error, HTTP_ERROR_SIZE, "%s", buffer->error ? buffer->error : curl_easy_strerror(code));
        return false;
    }
    if (curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response->status) != CURLE_OK) {
        snprintf(error, HTTP_ERROR_SIZE, "unable to read HTTP status");
        return false;
    }
    if (response->status < 200 || response->status >= 300) {
        snprintf(error, HTTP_ERROR_SIZE, "HTTP status %ld", response->status);
        return false;
    }
    if (curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &url) != CURLE_OK || !url ||
        strlen(url) > URL_MAX_LENGTH ||
        curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &content_type) != CURLE_OK) {
        snprintf(error, HTTP_ERROR_SIZE, "invalid response URL or metadata");
        return false;
    }

    response->https = strlen(url) >= 8 && ascii_equal(url, "https://", 8);
    response->url = copy_string(url);
    response->content_type = copy_string(content_type ? content_type : "");
    if (!response->url || !response->content_type) {
        snprintf(error, HTTP_ERROR_SIZE, "unable to allocate response metadata");
        return false;
    }
    return true;
}

bool http_get(const char *url, struct http_response *response, char error[HTTP_ERROR_SIZE])
{
    *response = (struct http_response){0};
    CURL *curl = curl_easy_init();
    if (!curl) {
        snprintf(error, HTTP_ERROR_SIZE, "unable to initialize HTTP request");
        return false;
    }

    struct body_buffer buffer = {.response = response};
    CURLcode code = configure(curl, url, &buffer);
    if (code == CURLE_OK) {
        code = curl_easy_perform(curl);
    }
    bool success = complete(curl, code, &buffer, error);
    curl_easy_cleanup(curl);
    if (!success) {
        http_response_free(response);
    }
    return success;
}

struct http_request {
    CURLM *multi;
    CURL *easy;
    struct http_response response;
    struct body_buffer buffer;
    bool attached;
};

struct http_request *http_start(const char *url, char error[HTTP_ERROR_SIZE])
{
    struct http_request *request = calloc(1, sizeof(*request));
    if (request) {
        request->easy = curl_easy_init();
        request->multi = curl_multi_init();
        request->buffer.response = &request->response;
        if (request->easy && request->multi &&
            configure(request->easy, url, &request->buffer) == CURLE_OK &&
            curl_multi_add_handle(request->multi, request->easy) == CURLM_OK) {
            request->attached = true;
            return request;
        }
    }

    http_request_free(request);
    snprintf(error, HTTP_ERROR_SIZE, "unable to start HTTP request");
    return NULL;
}

enum http_result http_update(struct http_request *request, struct http_response *response,
                             char error[HTTP_ERROR_SIZE])
{
    int running;
    CURLMcode code = curl_multi_perform(request->multi, &running);
    if (code != CURLM_OK) {
        snprintf(error, HTTP_ERROR_SIZE, "%s", curl_multi_strerror(code));
        return HTTP_FAILED;
    }
    if (running) {
        return HTTP_PENDING;
    }

    int messages;
    CURLMsg *message = curl_multi_info_read(request->multi, &messages);
    if (!message || message->msg != CURLMSG_DONE) {
        snprintf(error, HTTP_ERROR_SIZE, "HTTP request ended without a result");
        return HTTP_FAILED;
    }
    if (!complete(request->easy, message->data.result, &request->buffer, error)) {
        return HTTP_FAILED;
    }
    *response = request->response;
    request->response = (struct http_response){0};
    return HTTP_DONE;
}

bool http_wait_spec(struct http_request *request, fd_set *read, fd_set *write, fd_set *except,
                    int *nfds, struct timespec *timeout)
{
    int maximum;
    long milliseconds;
    if (curl_multi_fdset(request->multi, read, write, except, &maximum) != CURLM_OK ||
        curl_multi_timeout(request->multi, &milliseconds) != CURLM_OK) {
        return false;
    }
    if (maximum >= *nfds) {
        *nfds = maximum + 1;
    }
    /* Some resolver and connection states have no pollable descriptor yet. */
    if (milliseconds < 0 || milliseconds > 1000) {
        milliseconds = 1000;
    }
    *timeout = (struct timespec){milliseconds / 1000, (milliseconds % 1000) * 1000000};
    return true;
}

void http_request_free(struct http_request *request)
{
    if (!request) {
        return;
    }
    if (request->attached) {
        curl_multi_remove_handle(request->multi, request->easy);
    }
    curl_easy_cleanup(request->easy);
    if (request->multi) {
        curl_multi_cleanup(request->multi);
    }
    http_response_free(&request->response);
    free(request);
}

void http_response_free(struct http_response *response)
{
    free(response->body);
    free(response->url);
    free(response->content_type);
    *response = (struct http_response){0};
}
