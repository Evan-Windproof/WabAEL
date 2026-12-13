#ifndef WABAEL_COOKIES_H
#define WABAEL_COOKIES_H

#include <curl/curl.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void cookies_configure(bool enabled);
bool cookies_available(void);
CURLSH *cookies_share(void);
void cookies_check_limits(void);
void cookies_changed(void);
uint64_t cookies_generation(void);
size_t cookies_count(void);
bool cookies_clear(void);
void cookies_shutdown(void);

#endif
