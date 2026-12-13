#ifndef WABAEL_PROFILE_H
#define WABAEL_PROFILE_H

#include "config.h"
#include <stdint.h>

#define RECORD_LIMIT 4096
#define RECORD_TITLE 255
#define RECORD_CATEGORY 127

enum record_kind { BOOKMARKS, VISITS, SESSION };
enum record_field { RECORD_ADD, RECORD_DELETE, RECORD_NAME, RECORD_URL, RECORD_GROUP };

struct local_record {
    uint64_t id, time;
    char *title, *url, *group;
};
struct local_records {
    struct local_record *items;
    size_t count;
};
struct browser_profile {
    struct browser_config config, saved_config;
    struct search_provider provider;
    const char *search_override;
    char config_file[STORAGE_PATH], keys_file[STORAGE_PATH];
    char records_file[3][STORAGE_PATH];
    bool no_cookies;
    bool private_mode, no_config, session_cleared;
    unsigned theme_revision;
};

bool profile_init(struct browser_profile *profile, const char *path, bool no_config, bool private_mode,
                  const char *search_override);
void profile_apply(struct browser_profile *profile, const struct browser_config *config);
char *profile_url(const char *url, bool strip_credentials);
bool records_load(const struct browser_profile *profile, enum record_kind kind, struct local_records *out);
void records_free(struct local_records *records);
bool record_change(struct browser_profile *profile, enum record_kind kind, enum record_field field,
                   uint64_t id, const char *title, const char *url);
bool records_save_session(const struct browser_profile *profile, const struct local_records *records);
bool records_clear(struct browser_profile *profile, enum record_kind kind);

#endif
