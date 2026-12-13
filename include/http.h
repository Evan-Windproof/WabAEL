#ifndef WABAEL_HTTP_H
#define WABAEL_HTTP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/select.h>
#include <time.h>

#define HTTP_MAX_BODY (8u * 1024u * 1024u)
#define HTTP_MAX_HEADERS (64u * 1024u)
#define HTTP_ERROR_SIZE 192

struct http_metadata {
    char mime[128];
    char disposition[1024];
    char realm[128];
    char declared_length[32];
    long status;
    unsigned redirects;
    bool https, basic, attachment;
    uint64_t bytes;
    double seconds;
};

struct http_response {
    unsigned char *body;
    size_t length;
    long status;
    bool https;
    char *url;
    char *content_type;
    struct http_metadata meta;
};

struct http_request;
enum http_result { HTTP_PENDING, HTTP_DONE, HTTP_FAILED, HTTP_ATTACHMENT, HTTP_AUTH };
typedef bool (*http_sink)(void *context, const void *data, size_t length);

struct http_options {
    bool session, sensitive;
    const char *post;
    size_t post_length;
    const char *username, *password;
    uint64_t stream_limit;
    http_sink sink;
    void *sink_context;
};

bool http_get(const char *url, struct http_response *response, char error[HTTP_ERROR_SIZE]);
struct http_request *http_start_options(const char *url, const struct http_options *options,
                                        char error[HTTP_ERROR_SIZE]);
enum http_result http_update(struct http_request *request, struct http_response *response,
                             char error[HTTP_ERROR_SIZE]);
bool http_wait_spec(struct http_request *request, fd_set *read, fd_set *write, fd_set *except,
                    int *nfds, struct timespec *timeout);
void http_request_free(struct http_request *request);
void http_configure_limits(long connect, long request, long redirects);
void http_response_free(struct http_response *response);
uint64_t http_expected(const struct http_request *request);

#endif
