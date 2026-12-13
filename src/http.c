#define _POSIX_C_SOURCE 200809L
#include "http.h"
#include "cookies.h"
#include "profile.h"
#include "url.h"
#include "utils.h"

#include <curl/curl.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct http_request {
    CURLM *multi;
    CURL *easy;
    struct http_response response;
    struct http_options options;
    char *url, *post, *username, *password;
    const char *error;
    char type[512];
    size_t capacity, header_bytes, post_length, discarded;
    bool attached, use_cookies, offered;
    unsigned redirects;
    struct timespec started;
};

static long connect_timeout = 10, request_timeout = 30, max_redirects = 10;

void http_configure_limits(long connect, long request, long redirects)
{
    connect_timeout = connect >= 1 && connect <= 10 ? connect : 10;
    request_timeout = request >= 1 && request <= 30 ? request : 30;
    max_redirects = redirects >= 0 && redirects <= 10 ? redirects : 10;
}

static double elapsed(const struct timespec *start)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - start->tv_sec) + (double)(now.tv_nsec - start->tv_nsec) / 1e9;
}

static bool header_is(const char *header, const char *name)
{
    size_t n = strlen(name);
    return strlen(header) > n && header[n] == ':' && ascii_equal(header, name, n);
}

static void copy_header(char *dest, size_t bound, const char *line)
{
    const char *value = strchr(line, ':') + 1;
    while (*value == ' ' || *value == '\t') {
        ++value;
    }
    size_t n = strcspn(value, "\r\n");
    while (n && (value[n - 1] == ' ' || value[n - 1] == '\t')) {
        --n;
    }
    if (n < bound) {
        memcpy(dest, value, n);
        dest[n] = 0;
    }
}

static bool media_supported(const char *mime)
{
    return !strcmp(mime, "text/html") || !strcmp(mime, "application/xhtml+xml") ||
           !strcmp(mime, "text/plain");
}

/* An authentication header can carry multiple schemes, with commas in quoted values. */
static const char *auth_next(const char *value)
{
    bool quoted = false;
    for (; *value; ++value) {
        if (quoted && *value == '\\' && value[1]) {
            ++value;
        } else if (*value == '"') {
            quoted = !quoted;
        } else if (!quoted && *value == ',') {
            return value + 1;
        }
    }
    return value;
}

static void challenge(struct http_metadata *meta, const char *line)
{
    char value[512] = {0};
    copy_header(value, sizeof(value), line);
    for (const char *part = value; *part; part = auth_next(part)) {
        while (text_space((unsigned char)*part)) ++part;
        if (strlen(part) < 5 || !ascii_equal(part, "Basic", 5) ||
            (part[5] && part[5] != ',' && !text_space((unsigned char)part[5]))) continue;
        meta->basic = true;
        const char *realm = part + 5;
        while (text_space((unsigned char)*realm)) ++realm;
        if (strlen(realm) < 5 || !ascii_equal(realm, "realm", 5)) return;
        realm += 5;
        while (text_space((unsigned char)*realm)) ++realm;
        if (*realm++ != '=') return;
        while (text_space((unsigned char)*realm)) ++realm;
        bool quoted = *realm == '"';
        realm += quoted;
        size_t i = 0;
        while (*realm && i + 1 < sizeof(meta->realm) &&
               (quoted ? *realm != '"' : *realm != ',' && !text_space((unsigned char)*realm))) {
            if (quoted && *realm == '\\' && realm[1]) ++realm;
            meta->realm[i++] = *realm++;
        }
        meta->realm[i] = 0;
        return;
    }
}

static size_t receive_header(char *data, size_t size, size_t count, void *context)
{
    struct http_request *request = context;
    if (!size || count > (HTTP_MAX_HEADERS - request->header_bytes) / size) {
        request->error = "response headers exceed the 64 KiB limit";
        return 0;
    }
    size_t length = size * count;
    request->header_bytes += length;

    char line[2048];
    if (length > 11 && request->use_cookies && data[10] == ':' &&
        ascii_equal(data, "Set-Cookie", 10)) cookies_changed();
    if (length >= sizeof(line)) {
        if (ascii_equal(data, "Content-Disposition:", 20) || ascii_equal(data, "Content-Type:", 13)) {
            request->error = "response metadata exceeds header limit";
            return 0;
        }
        return length;
    }
    memcpy(line, data, length);
    line[length] = 0;
    if (length >= 5 && !memcmp(line, "HTTP/", 5)) {
        const char *status = strchr(line, ' ');
        request->response.meta = (struct http_metadata){.status = status ? strtol(status + 1, NULL, 10) : 0};
        request->type[0] = 0;

    } else if (header_is(line, "Content-Type")) {
        if (length >= sizeof(request->type)) {
            request->error = "response metadata exceeds header limit";
            return 0;
        }
        copy_header(request->type, sizeof(request->type), line);
    } else if (header_is(line, "Content-Disposition")) {
        if (length >= sizeof(request->response.meta.disposition)) {
            request->error = "response metadata exceeds header limit";
            return 0;
        }
        copy_header(request->response.meta.disposition, sizeof(request->response.meta.disposition), line);
    } else if (header_is(line, "Content-Length")) {
        copy_header(request->response.meta.declared_length,
                    sizeof(request->response.meta.declared_length), line);
    } else if (header_is(line, "WWW-Authenticate")) {
        challenge(&request->response.meta, line);
    } else if (*line == '\r' || *line == '\n') {
        struct http_metadata *meta = &request->response.meta;
        const char *type = request->type;
        size_t n = strcspn(type, "; \t");
        if (n < sizeof(meta->mime)) {
            for (size_t i = 0; i < n; ++i) {
                char ch = type[i];
                meta->mime[i] = ch >= 'A' && ch <= 'Z' ? (char)(ch + ('a' - 'A')) : ch;
            }
            meta->mime[n] = 0;
        }
        const char *disposition = meta->disposition;
        meta->attachment = strlen(disposition) >= 10 && ascii_equal(disposition, "attachment", 10) &&
                           (!disposition[10] || disposition[10] == ';' || disposition[10] == ' ');
        bool body_expected = meta->status != 204 && meta->status != 205 &&
                             strcmp(meta->declared_length, "0");
        if (!request->options.sink && meta->status >= 200 && meta->status < 300 &&
            (meta->attachment || (body_expected && !media_supported(meta->mime)))) {
            request->offered = true;
            return 0;
        }
    }
    return length;
}

static size_t receive_body(char *data, size_t size, size_t count, void *context)
{
    struct http_request *request = context;
    if (size && count > SIZE_MAX / size) {
        return 0;
    }
    size_t length = size * count;
    long status = request->response.meta.status;
    if (status < 200 || status >= 300) {
        if (length > HTTP_MAX_BODY - request->discarded) {
            request->error = "discarded response data exceeds the 8 MiB limit";
            return 0;
        }
        request->discarded += length;
        return length;
    }
    if (request->options.sink) {
        if (!request->options.sink(request->options.sink_context, data, length)) {
            request->error = "download stopped by the file writer";
            return 0;
        }
        request->response.meta.bytes += length;
        return length;
    }

    struct http_response *response = &request->response;
    if (length > HTTP_MAX_BODY - response->length) {
        request->error = "response body exceeds the 8 MiB limit";
        return 0;
    }
    size_t needed = response->length + length + 1;
    if (needed > request->capacity) {
        size_t capacity = request->capacity ? request->capacity : 4096;
        while (capacity < needed) {
            capacity *= 2;
        }
        if (capacity > HTTP_MAX_BODY + 1u) {
            capacity = HTTP_MAX_BODY + 1u;
        }
        unsigned char *body = realloc(response->body, capacity);
        if (!body) {
            request->error = "unable to allocate response buffer";
            return 0;
        }
        response->body = body;
        request->capacity = capacity;
    }
    memcpy(response->body + response->length, data, length);
    response->length += length;
    response->body[response->length] = 0;
    response->meta.bytes = response->length;
    return length;
}

uint64_t http_expected(const struct http_request *request)
{
    const char *length = request->response.meta.declared_length;
    if (!*length || strlen(length) > 19 || strspn(length, "0123456789") != strlen(length)) {
        return 0;
    }
    return (uint64_t)strtoull(length, NULL, 10);
}

static CURLcode configure(struct http_request *request)
{
    CURL *curl = request->easy;
#define SET(option, value) do { CURLcode code = curl_easy_setopt(curl, option, value); if (code) return code; } while (0)
    SET(CURLOPT_URL, request->url);
#if LIBCURL_VERSION_NUM >= 0x075500
    SET(CURLOPT_PROTOCOLS_STR, "http,https");
#else
    SET(CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
#endif
    SET(CURLOPT_FOLLOWLOCATION, 0L);
    SET(CURLOPT_SUPPRESS_CONNECT_HEADERS, 1L);
    SET(CURLOPT_SSL_VERIFYPEER, 1L);
    SET(CURLOPT_SSL_VERIFYHOST, 2L);
    const char *ca = getenv("SSL_CERT_FILE");
    if (ca && *ca == '/') {
        SET(CURLOPT_CAINFO, ca);
    }
    SET(CURLOPT_CONNECTTIMEOUT, connect_timeout);
    double remaining = (request->options.sink ? 3600.0 : (double)request_timeout) - elapsed(&request->started);
    if (remaining <= 0) {
        return CURLE_OPERATION_TIMEDOUT;
    }
    SET(CURLOPT_TIMEOUT_MS, (long)(remaining * 1000) + 1);
    if (request->options.sink) {
        SET(CURLOPT_MAXFILESIZE_LARGE, (curl_off_t)request->options.stream_limit);
        SET(CURLOPT_LOW_SPEED_LIMIT, 1L);
        SET(CURLOPT_LOW_SPEED_TIME, request_timeout);
    } else {
        SET(CURLOPT_ACCEPT_ENCODING, "");
    }
    SET(CURLOPT_NOSIGNAL, 1L);
    SET(CURLOPT_USERAGENT, "WabAEL/" WABAEL_VERSION);
    SET(CURLOPT_HEADERFUNCTION, receive_header);
    SET(CURLOPT_HEADERDATA, request);
    SET(CURLOPT_WRITEFUNCTION, receive_body);
    SET(CURLOPT_WRITEDATA, request);
    if (request->use_cookies) {
        CURLSH *share = cookies_share();
        if (share) {
            SET(CURLOPT_SHARE, share);
            SET(CURLOPT_COOKIEFILE, "");
        }
    }
    if (request->options.sensitive || request->post || request->username) {
        SET(CURLOPT_FRESH_CONNECT, 1L);
        SET(CURLOPT_FORBID_REUSE, 1L);
    }
    if (request->post) {
        SET(CURLOPT_POST, 1L);
        SET(CURLOPT_POSTFIELDSIZE_LARGE, (curl_off_t)request->post_length);
        SET(CURLOPT_POSTFIELDS, request->post);
    }
    if (request->username) {
        SET(CURLOPT_HTTPAUTH, (long)CURLAUTH_BASIC);
        SET(CURLOPT_USERNAME, request->username);
        SET(CURLOPT_PASSWORD, request->password);
    }
#undef SET
    return CURLE_OK;
}

static void detach(struct http_request *request)
{
    if (request->attached) {
        curl_multi_remove_handle(request->multi, request->easy);
        request->attached = false;
    }
    curl_easy_cleanup(request->easy);
    request->easy = NULL;
    if (request->use_cookies) {
        if (!cookies_available()) cookies_clear();
        cookies_check_limits();
    }
}

static bool attach(struct http_request *request, char error[HTTP_ERROR_SIZE])
{
    request->easy = curl_easy_init();
    CURLcode code = request->easy ? configure(request) : CURLE_OUT_OF_MEMORY;
    if (code || curl_multi_add_handle(request->multi, request->easy) != CURLM_OK) {
        snprintf(error, HTTP_ERROR_SIZE, "%s", code ? curl_easy_strerror(code) : "unable to schedule HTTP request");
        return false;
    }
    request->attached = true;
    return true;
}

struct http_request *http_start_options(const char *url, const struct http_options *options,
                                        char error[HTTP_ERROR_SIZE])
{
    struct http_request *request = calloc(1, sizeof(*request));
    if (!request) {
        snprintf(error, HTTP_ERROR_SIZE, "unable to allocate HTTP request");
        return NULL;
    }
    request->options = (struct http_options){.sensitive = options->sensitive,
                        .stream_limit = options->stream_limit,
                        .sink = options->sink, .sink_context = options->sink_context};
    request->use_cookies = options->session && cookies_available();
    request->url = profile_url(url, true);
    request->multi = curl_multi_init();
    clock_gettime(CLOCK_MONOTONIC, &request->started);
    bool valid = request->url && request->multi;
    if (options->post) {
        request->post_length = options->post_length;
        if (options->post_length <= 1024u * 1024u) {
            request->post = malloc(options->post_length + 1);
        }
        if (request->post) {
            memcpy(request->post, options->post, options->post_length);
            request->post[options->post_length] = 0;
        }
        valid = valid && request->post;
    }
    if (options->username) {
        request->username = copy_string(options->username);
        request->password = copy_string(options->password ? options->password : "");
        valid = valid && request->username && request->password && url_https(url);
    }
    if (!valid) {
        snprintf(error, HTTP_ERROR_SIZE, "invalid, oversized, or unsafe HTTP request");
    }
    if (!valid || !attach(request, error)) {
        http_request_free(request);
        return NULL;
    }
    return request;
}

static enum http_result redirect(struct http_request *request, const char *location,
                                 char error[HTTP_ERROR_SIZE])
{
    char *url = profile_url(location, true);
    if (!url) {
        snprintf(error, HTTP_ERROR_SIZE, "redirect protocol is not allowed");
        return HTTP_FAILED;
    }
    bool same = url_same_origin(request->url, url);
    if (!same && (request->options.sensitive || request->post || request->username)) {
        free(url);
        snprintf(error, HTTP_ERROR_SIZE, "cross-origin redirect blocked for sensitive request");
        return HTTP_FAILED;
    }
    if (url_https(request->url) && !url_https(url)) {
        secure_free(url);
        snprintf(error, HTTP_ERROR_SIZE, "HTTPS downgrade redirect blocked");
        return HTTP_FAILED;
    }
    if (request->redirects >= (unsigned)max_redirects) {
        free(url);
        snprintf(error, HTTP_ERROR_SIZE, "maximum redirects exceeded");
        return HTTP_FAILED;
    }
    long status = request->response.meta.status;
    detach(request);
    if (status == 301 || status == 302 || status == 303) {
        if (request->post) {
            secure_clear(request->post, request->post_length);
            free(request->post);
            request->post = NULL;
        }
    }
    /* Credentials are valid only for the resource the user confirmed. */
    secure_free(request->username);
    secure_free(request->password);
    request->username = request->password = NULL;
    secure_free(request->url);
    request->url = url;
    request->use_cookies &= same;
    ++request->redirects;
    request->offered = false;
    request->error = NULL;
    request->type[0] = 0;
    request->response.meta = (struct http_metadata){0};
    return attach(request, error) ? HTTP_PENDING : HTTP_FAILED;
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
    int left;
    CURLMsg *message = curl_multi_info_read(request->multi, &left);
    if (!message || message->msg != CURLMSG_DONE) {
        snprintf(error, HTTP_ERROR_SIZE, "HTTP request ended without a result");
        return HTTP_FAILED;
    }
    CURLcode result = message->data.result;
    struct http_metadata *meta = &request->response.meta;
    long status = 0;
    curl_easy_getinfo(request->easy, CURLINFO_RESPONSE_CODE, &status);
    if (result == CURLE_OK && (status == 301 || status == 302 || status == 303 ||
                                status == 307 || status == 308)) {
        char *location = NULL;
        if (curl_easy_getinfo(request->easy, CURLINFO_REDIRECT_URL, &location) == CURLE_OK && location) {
            return redirect(request, location, error);
        }
    }
    if (result != CURLE_OK && !request->offered) {
        snprintf(error, HTTP_ERROR_SIZE, "%s", request->error ? request->error : curl_easy_strerror(result));
        return HTTP_FAILED;
    }
    enum http_result state = HTTP_DONE;
    if (request->offered) {
        if (meta->attachment) snprintf(error, HTTP_ERROR_SIZE, "Attachment requires download confirmation");
        else if (*meta->mime) snprintf(error, HTTP_ERROR_SIZE, "unsupported response type: %s", meta->mime);
        else snprintf(error, HTTP_ERROR_SIZE, "unsupported response type (missing Content-Type)");
        state = HTTP_ATTACHMENT;
    } else if (status == 401 && meta->basic && !request->options.sink) {
        snprintf(error, HTTP_ERROR_SIZE, "HTTP status 401: Basic authentication required");
        state = HTTP_AUTH;
    } else if (status < 200 || status >= 300) {
        snprintf(error, HTTP_ERROR_SIZE, "HTTP status %ld", status);
        return HTTP_FAILED;
    }
    meta->status = status;
    meta->https = url_https(request->url);
    meta->redirects = request->redirects;
    meta->seconds = elapsed(&request->started);
    request->response.url = copy_string(request->url);
    request->response.content_type = copy_string(request->type);
    if (!request->response.url || !request->response.content_type) {
        snprintf(error, HTTP_ERROR_SIZE, "unable to allocate response metadata");
        return HTTP_FAILED;
    }
    request->response.status = status;
    request->response.https = meta->https;
    *response = request->response;
    request->response = (struct http_response){0};
    return state;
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
    if (milliseconds < 0 || milliseconds > 1000) {
        milliseconds = 1000;
    }
    *timeout = (struct timespec){milliseconds / 1000, (milliseconds % 1000) * 1000000};
    return true;
}

bool http_get(const char *url, struct http_response *response, char error[HTTP_ERROR_SIZE])
{
    struct http_request *request = http_start_options(url, &(struct http_options){0}, error);
    if (!request) {
        return false;
    }

    *response = (struct http_response){0};
    enum http_result state;
    while ((state = http_update(request, response, error)) == HTTP_PENDING) {
        fd_set in, out, errors;
        FD_ZERO(&in);
        FD_ZERO(&out);
        FD_ZERO(&errors);
        int n = 0;
        struct timespec timeout;
        if (!http_wait_spec(request, &in, &out, &errors, &n, &timeout) ||
            (pselect(n, &in, &out, &errors, &timeout, NULL) < 0 && errno != EINTR)) {
            snprintf(error, HTTP_ERROR_SIZE, "unable to wait for HTTP response");
            state = HTTP_FAILED;
            break;
        }
    }
    http_request_free(request);
    if (state != HTTP_DONE) {
        http_response_free(response);
    }
    return state == HTTP_DONE;
}

void http_request_free(struct http_request *request)
{
    if (request) {
        detach(request);
        if (request->multi) {
            curl_multi_cleanup(request->multi);
        }
        http_response_free(&request->response);
        if (request->post) {
            secure_clear(request->post, request->post_length);
            free(request->post);
        }
        secure_free(request->username);
        secure_free(request->password);
        secure_free(request->url);
        free(request);
    }
}

void http_response_free(struct http_response *response)
{
    if (response->body) secure_clear(response->body, response->length);
    free(response->body);
    secure_free(response->url);
    free(response->content_type);
    *response = (struct http_response){0};
}
