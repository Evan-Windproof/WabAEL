#ifndef WABAEL_HTTP_H
#define WABAEL_HTTP_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/select.h>

#define HTTP_MAX_BODY (8u * 1024u * 1024u)
#define HTTP_ERROR_SIZE 192

struct http_response {
    unsigned char *body;
    size_t length;
    long status;
    bool https;
    char *url;
    char *content_type;
};

struct http_request;
enum http_result { HTTP_PENDING, HTTP_DONE, HTTP_FAILED };

bool http_get(const char *url, struct http_response *response, char error[HTTP_ERROR_SIZE]);
struct http_request *http_start(const char *url, char error[HTTP_ERROR_SIZE]);
enum http_result http_update(struct http_request *request, struct http_response *response,
                             char error[HTTP_ERROR_SIZE]);
bool http_wait_spec(struct http_request *request, fd_set *read, fd_set *write, fd_set *except,
                    int *nfds, struct timespec *timeout);
void http_request_free(struct http_request *request);
void http_configure_limits(long connect, long request, long redirects);
void http_response_free(struct http_response *response);

#endif
