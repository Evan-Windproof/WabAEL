#ifndef WABAEL_FORMS_H
#define WABAEL_FORMS_H

#include "http.h"
#include <libxml/tree.h>

#define FORM_CONTROL_ACTION 100u
#define FORM_OPTION_LIMIT 128u
#define FORM_VALUE_LIMIT 16384u

enum control_type { CONTROL_TEXT, CONTROL_PASSWORD, CONTROL_NUMBER, CONTROL_HIDDEN,
                    CONTROL_CHECK, CONTROL_RADIO, CONTROL_SELECT, CONTROL_AREA,
                    CONTROL_SUBMIT, CONTROL_RESET, CONTROL_BUTTON, CONTROL_UNSUPPORTED };

struct form_option {
    char *label, *value;
    bool disabled, initial, selected;
};

struct form_control {
    const xmlNode *node;
    char *name, *label, *initial, *value;
    enum control_type type;
    size_t owner, limit, option_count;
    struct form_option *options;
    bool disabled, readonly, required, multiple, checked, initial_check, override;
};

struct html_form {
    const xmlNode *node;
    char *id, *url;
    bool post, unsupported;
};

struct forms {
    struct html_form *items;
    struct form_control *controls;
    size_t count, control_count, bytes, item_capacity, control_capacity;
    bool limited;
};

struct form_submission {
    char *url, *body;
    bool post, cross_origin, downgrade;
};

bool forms_control_tag(const xmlNode *node);
struct forms *forms_parse(const xmlNode *root, const char *base, const char *effective);
void forms_clear_nodes(struct forms *forms);
void forms_free(struct forms *forms);
void forms_clear_passwords(struct forms *forms);
bool form_set(struct form_control *control, const char *value);
void form_toggle(struct forms *forms, size_t index);
bool form_reset(struct forms *forms, size_t owner);
bool form_prepare(const struct forms *forms, size_t index, const char *source,
                  struct form_submission *submit, char error[HTTP_ERROR_SIZE]);
void form_submission_free(struct form_submission *submit);

#endif
