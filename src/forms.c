#include "forms.h"
#include "html.h"
#include "url.h"
#include "profile.h"
#include "utils.h"

#include <curl/curl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define FORM_COUNT 128u
#define CONTROL_COUNT 512u
#define PAIR_BYTES (128u * 1024u)
#define MODEL_BYTES (2u * 1024u * 1024u)
#define NO_OWNER SIZE_MAX

static bool omitted(const xmlNode *node)
{
    return html_is(node, "template") || html_is(node, "script") || html_is(node, "style") ||
           html_is(node, "head") || html_is(node, "iframe") || html_is(node, "noscript") ||
           html_is(node, "svg") || html_is(node, "object");
}

bool forms_control_tag(const xmlNode *node)
{
    return html_is(node, "input") || html_is(node, "button") || html_is(node, "textarea") ||
           html_is(node, "select");
}

static bool has(const xmlNode *node, const char *key)
{
    return xmlHasProp(node, BAD_CAST key) != NULL;
}

static char *bounded(struct forms *forms, xmlChar *value, size_t limit)
{
    size_t size = value ? strlen((const char *)value) : 0;
    if (size > limit || forms->bytes >= MODEL_BYTES || size + 1 > MODEL_BYTES - forms->bytes) {
        forms->limited = true;
        xmlFree(value);
        return NULL;
    }
    char *copy = copy_string(size ? (const char *)value : "");
    if (!copy) {
        forms->limited = true;
    } else {
        forms->bytes += size + 1;
    }
    xmlFree(value);
    return copy;
}

static char *attr(struct forms *forms, const xmlNode *node, const char *name, size_t limit)
{
    return bounded(forms, xmlGetProp(node, BAD_CAST name), limit);
}

static void collect_forms(struct forms *forms, const xmlNode *node, const char *base,
                          const char *effective, unsigned depth)
{
    if (depth > HTML_MAX_DEPTH) {
        forms->limited = true;
        return;
    }
    for (; node; node = node->next) {
        if (node->type != XML_ELEMENT_NODE || omitted(node)) continue;
        if (html_is(node, "form")) {
            if (forms->count == FORM_COUNT) {
                forms->limited = true;
                return;
            }
            struct html_form *form = &forms->items[forms->count++];
            form->node = node;
            form->id = attr(forms, node, "id", 256);
            char *action = attr(forms, node, "action", URL_MAX_LENGTH);
            char *method = attr(forms, node, "method", 40);
            char *enctype = attr(forms, node, "enctype", 96);
            form->post = method && !strcasecmp(method, "post");
            form->unsupported = !action || !method || !enctype ||
                (*method && strcasecmp(method, "get") && strcasecmp(method, "post")) ||
                (*enctype && strcasecmp(enctype, "application/x-www-form-urlencoded"));
            if (action && url_resolve(*action ? base : effective, action, &form->url) != URL_OK) {
                form->unsupported = true;
            }
            free(action);
            free(method);
            free(enctype);
        }
        if (node->children) collect_forms(forms, node->children, base, effective, depth + 1);
    }
}

static size_t owner_of(const struct forms *forms, const xmlNode *node, size_t fallback)
{
    xmlChar *id = xmlGetProp(node, BAD_CAST "form");
    if (!id) return fallback;
    size_t owner = NO_OWNER;
    for (size_t i = 0; *id && i < forms->count; ++i) {
        if (forms->items[i].id && !strcmp(forms->items[i].id, (const char *)id)) {
            owner = i;
            break;
        }
    }
    xmlFree(id);
    return owner;
}

static bool disabled_control(const xmlNode *node)
{
    if (has(node, "disabled")) return true;
    for (const xmlNode *child = node, *parent = node->parent; parent;
         child = parent, parent = parent->parent) {
        if (!html_is(parent, "fieldset") || !has(parent, "disabled")) continue;
        const xmlNode *first = parent->children;
        while (first && !html_is(first, "legend")) first = first->next;
        if (child != first) return true;
    }
    return false;
}

static enum control_type control_type(const xmlNode *node)
{
    if (html_is(node, "textarea")) return CONTROL_AREA;
    if (html_is(node, "select")) return CONTROL_SELECT;
    xmlChar *type = xmlGetProp(node, BAD_CAST "type");
    static const struct { const char *name; enum control_type type; } types[] = {
        {"text", CONTROL_TEXT}, {"search", CONTROL_TEXT}, {"email", CONTROL_TEXT},
        {"url", CONTROL_TEXT}, {"tel", CONTROL_TEXT}, {"number", CONTROL_NUMBER},
        {"password", CONTROL_PASSWORD}, {"hidden", CONTROL_HIDDEN}, {"checkbox", CONTROL_CHECK},
        {"radio", CONTROL_RADIO}, {"submit", CONTROL_SUBMIT}, {"reset", CONTROL_RESET},
        {"button", CONTROL_BUTTON}
    };
    bool button = html_is(node, "button");
    enum control_type result = button ? CONTROL_SUBMIT : CONTROL_TEXT;
    if (type && *type) {
        result = CONTROL_UNSUPPORTED;
        for (size_t i = button ? 9 : 0; i < sizeof(types) / sizeof(*types); ++i) {
            if (!strcasecmp((const char *)type, types[i].name)) {
                result = types[i].type;
                break;
            }
        }
    }
    xmlFree(type);
    return result;
}

static void add_option(struct forms *forms, struct form_control *control,
                       const xmlNode *node, bool disabled_group)
{
    if (control->option_count == FORM_OPTION_LIMIT) {
        forms->limited = true;
        return;
    }
    struct form_option *option = &control->options[control->option_count++];
    option->label = bounded(forms, xmlNodeGetContent(node), 256);
    option->value = bounded(forms, has(node, "value") ? xmlGetProp(node, BAD_CAST "value") :
                            xmlNodeGetContent(node), FORM_VALUE_LIMIT);
    option->disabled = disabled_group || has(node, "disabled");
    option->initial = has(node, "selected");
}

static void collect_options(struct forms *forms, struct form_control *control, const xmlNode *node)
{
    for (; node; node = node->next) {
        if (html_is(node, "optgroup")) {
            bool disabled = has(node, "disabled");
            for (const xmlNode *child = node->children; child; child = child->next) {
                if (html_is(child, "option")) add_option(forms, control, child, disabled);
            }
        } else if (html_is(node, "option")) {
            add_option(forms, control, node, false);
        }
    }
}

static void defaults_select(struct form_control *control)
{
    size_t selected = SIZE_MAX;
    size_t first = SIZE_MAX;
    for (size_t i = 0; i < control->option_count; ++i) {
        struct form_option *option = &control->options[i];
        if (!option->disabled && first == SIZE_MAX) first = i;
        if (option->initial) selected = i;
        option->selected = option->initial;
    }
    if (!control->multiple) {
        if (selected == SIZE_MAX) selected = first;
        for (size_t i = 0; i < control->option_count; ++i) {
            control->options[i].initial = control->options[i].selected = i == selected;
        }
    }
}

static void add_control(struct forms *forms, const xmlNode *node, size_t owner, bool hidden)
{
    if (forms->limited || forms->control_count == CONTROL_COUNT) {
        forms->limited = true;
        return;
    }
    struct form_control *control = &forms->controls[forms->control_count++];
    control->node = node;
    control->owner = owner_of(forms, node, owner);
    control->type = control_type(node);
    control->disabled = disabled_control(node);
    control->readonly = (control->type == CONTROL_TEXT || control->type == CONTROL_NUMBER ||
                         control->type == CONTROL_AREA || control->type == CONTROL_PASSWORD) &&
                        has(node, "readonly");
    control->required = has(node, "required");
    control->multiple = has(node, "multiple");
    control->initial_check = control->checked = has(node, "checked");
    control->override = has(node, "formaction") || has(node, "formmethod") ||
                        has(node, "formenctype") || has(node, "formtarget");
    control->name = attr(forms, node, "name", 512);
    control->limit = FORM_VALUE_LIMIT;
    char *maximum = attr(forms, node, "maxlength", 32);
    if ((control->type == CONTROL_TEXT || control->type == CONTROL_PASSWORD ||
         control->type == CONTROL_AREA) && maximum && *maximum &&
        strspn(maximum, "0123456789") == strlen(maximum)) {
        unsigned long limit = strtoul(maximum, NULL, 10);
        if (limit < FORM_VALUE_LIMIT) control->limit = (size_t)limit;
    }
    free(maximum);
    if (control->type == CONTROL_AREA) {
        control->initial = bounded(forms, xmlNodeGetContent(node), FORM_VALUE_LIMIT);
    } else if (control->type == CONTROL_PASSWORD) {
        control->initial = bounded(forms, NULL, 0);
    } else if ((control->type == CONTROL_CHECK || control->type == CONTROL_RADIO) && !has(node, "value")) {
        control->initial = copy_string("on");
        forms->bytes += 3;
    } else {
        control->initial = attr(forms, node, "value", FORM_VALUE_LIMIT);
    }
    control->value = control->initial ? copy_string(control->initial) : NULL;
    if (!control->value) forms->limited = true;
    if (control->type == CONTROL_SELECT) {
        size_t bytes = FORM_OPTION_LIMIT * sizeof(*control->options);
        if (forms->bytes <= MODEL_BYTES && bytes <= MODEL_BYTES - forms->bytes) {
            control->options = calloc(FORM_OPTION_LIMIT, sizeof(*control->options));
        }
        if (control->options) {
            forms->bytes += bytes;
            collect_options(forms, control, node->children);
            defaults_select(control);
        } else {
            forms->limited = true;
        }
    }
    control->label = attr(forms, node, "aria-label", 256);
    if (control->label && !*control->label) {
        const xmlNode *parent = node->parent;
        while (parent && !html_is(parent, "label")) parent = parent->parent;
        if (parent || html_is(node, "button")) {
            free(control->label);
            control->label = bounded(forms, xmlNodeGetContent(parent ? parent : node), 256);
        }
    }
    if (control->label && !*control->label && has(node, "placeholder")) {
        free(control->label);
        control->label = attr(forms, node, "placeholder", 256);
    }
    if (hidden) control->node = NULL;
    if (control->type == CONTROL_RADIO && control->checked && control->name && *control->name) {
        for (size_t i = 0; i + 1 < forms->control_count; ++i) {
            struct form_control *other = &forms->controls[i];
            if (other->type == CONTROL_RADIO && other->owner == control->owner &&
                other->name && !strcmp(other->name, control->name)) {
                other->initial_check = other->checked = false;
            }
        }
    }
}

static void collect_controls(struct forms *forms, const xmlNode *node, size_t owner,
                             bool hidden, unsigned depth)
{
    if (depth > HTML_MAX_DEPTH) return;
    for (; node; node = node->next) {
        if (node->type != XML_ELEMENT_NODE || omitted(node)) continue;
        size_t next = owner;
        if (html_is(node, "form")) {
            next = NO_OWNER;
            for (size_t i = 0; i < forms->count; ++i) {
                if (forms->items[i].node == node) {
                    next = i;
                    break;
                }
            }
        }
        bool invisible = hidden || has(node, "hidden");
        if (forms_control_tag(node)) add_control(forms, node, next, invisible);
        else if (node->children) collect_controls(forms, node->children, next, invisible, depth + 1);
    }
}

/* Associate explicit labels in document order, even when they precede the control. */
static void labels(struct forms *forms, const xmlNode *node, unsigned depth)
{
    if (depth > HTML_MAX_DEPTH) return;
    for (; node; node = node->next) {
        if (node->type != XML_ELEMENT_NODE || omitted(node)) continue;
        if (html_is(node, "label") && has(node, "for")) {
            xmlChar *id = xmlGetProp(node, BAD_CAST "for");
            for (size_t i = 0; id && *id && i < forms->control_count; ++i) {
                struct form_control *control = &forms->controls[i];
                if (!control->node || !has(control->node, "id")) continue;
                xmlChar *candidate = xmlGetProp(control->node, BAD_CAST "id");
                bool same = candidate && !xmlStrcmp(id, candidate);
                xmlFree(candidate);
                if (same) {
                    if (control->label && !*control->label) {
                        free(control->label);
                        control->label = bounded(forms, xmlNodeGetContent(node), 256);
                    }
                    break;
                }
            }
            xmlFree(id);
        }
        if (node->children && !forms_control_tag(node)) labels(forms, node->children, depth + 1);
    }
}

struct forms *forms_parse(const xmlNode *root, const char *base, const char *effective)
{
    struct forms *forms = calloc(1, sizeof(*forms));
    if (!forms) return NULL;
    forms->items = calloc(FORM_COUNT, sizeof(*forms->items));
    forms->controls = calloc(CONTROL_COUNT, sizeof(*forms->controls));
    if (!forms->items || !forms->controls) {
        forms_free(forms);
        return NULL;
    }
    collect_forms(forms, root, base, effective, 0);
    collect_controls(forms, root, NO_OWNER, false, 0);
    if (forms->control_count && !forms->limited) labels(forms, root, 0);
    if (!forms->count && !forms->control_count && !forms->limited) {
        forms_free(forms);
        return NULL;
    }
    forms->item_capacity = FORM_COUNT;
    forms->control_capacity = CONTROL_COUNT;
    if (forms->count) {
        struct html_form *fit = realloc(forms->items, forms->count * sizeof(*forms->items));
        if (fit) {
            forms->items = fit;
            forms->item_capacity = forms->count;
        }
    }
    if (forms->control_count) {
        struct form_control *fit = realloc(forms->controls, forms->control_count * sizeof(*forms->controls));
        if (fit) {
            forms->controls = fit;
            forms->control_capacity = forms->control_count;
        }
    }
    return forms;
}

void forms_clear_nodes(struct forms *forms)
{
    if (!forms) return;
    for (size_t i = 0; i < forms->count; ++i) forms->items[i].node = NULL;
    for (size_t i = 0; i < forms->control_count; ++i) forms->controls[i].node = NULL;
}

bool form_set(struct form_control *control, const char *value)
{
    if (strlen(value) > FORM_VALUE_LIMIT || !utf8_valid((const unsigned char *)value, strlen(value))) return false;
    char *copy = copy_string(value);
    if (!copy) return false;
    secure_free(control->value);
    control->value = copy;
    return true;
}

void forms_clear_passwords(struct forms *forms)
{
    if (!forms) return;
    for (size_t i = 0; i < forms->control_count; ++i) {
        struct form_control *control = &forms->controls[i];
        if (control->type == CONTROL_PASSWORD && control->value) {
            secure_clear(control->value, strlen(control->value));
        }
    }
}

void forms_free(struct forms *forms)
{
    if (!forms) return;
    for (size_t i = 0; i < forms->count; ++i) {
        free(forms->items[i].id);
        secure_free(forms->items[i].url);
    }
    for (size_t i = 0; i < forms->control_count; ++i) {
        struct form_control *control = &forms->controls[i];
        free(control->name);
        free(control->label);
        secure_free(control->initial);
        secure_free(control->value);
        for (size_t j = 0; j < control->option_count; ++j) {
            free(control->options[j].label);
            secure_free(control->options[j].value);
        }
        free(control->options);
    }
    free(forms->items);
    free(forms->controls);
    free(forms);
}

void form_toggle(struct forms *forms, size_t index)
{
    struct form_control *control = &forms->controls[index];
    if (control->disabled) return;
    if (control->type == CONTROL_CHECK) {
        control->checked = !control->checked;
    } else if (control->type == CONTROL_RADIO) {
        for (size_t i = 0; control->name && *control->name && i < forms->control_count; ++i) {
            struct form_control *other = &forms->controls[i];
            if (control->owner == other->owner && other->type == CONTROL_RADIO &&
                other->name && !strcmp(control->name, other->name)) other->checked = false;
        }
        control->checked = true;
    }
}

bool form_reset(struct forms *forms, size_t owner)
{
    if (owner >= forms->count) return false;
    bool ok = true;
    for (size_t i = 0; i < forms->control_count; ++i) {
        struct form_control *control = &forms->controls[i];
        if (control->owner != owner) continue;
        if (control->initial && !form_set(control, control->initial)) ok = false;
        control->checked = control->initial_check;
        for (size_t j = 0; j < control->option_count; ++j) {
            control->options[j].selected = control->options[j].initial;
        }
    }
    return ok;
}

static bool encoded(char *output, size_t *used, const char *value)
{
    static const char hex[] = "0123456789ABCDEF";
    for (const unsigned char *in = (const unsigned char *)value; *in; ++in) {
        unsigned char c = *in;
        if (*used > PAIR_BYTES - 6) return false;
        if (c == '\r' || c == '\n') {
            memcpy(output + *used, "%0D%0A", 6);
            *used += 6;
            if (c == '\r' && in[1] == '\n') ++in;
        } else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || strchr("*-._", c)) {
            output[(*used)++] = (char)c;
        } else if (c == ' ') {
            output[(*used)++] = '+';
        } else {
            output[(*used)++] = '%';
            output[(*used)++] = hex[c >> 4];
            output[(*used)++] = hex[c & 15];
        }
    }
    return true;
}

static bool pair(char *data, size_t *length, const char *name, const char *value)
{
    if (*length > PAIR_BYTES - 2) return false;
    if (*length) data[(*length)++] = '&';
    if (!encoded(data, length, name)) return false;
    data[(*length)++] = '=';
    return encoded(data, length, value);
}

static bool checked_radio(const struct forms *forms, const struct form_control *control)
{
    for (size_t i = 0; i < forms->control_count; ++i) {
        const struct form_control *other = &forms->controls[i];
        if (other->type == CONTROL_RADIO && other->owner == control->owner && other->checked &&
            !other->disabled && (other == control || (*control->name && !strcmp(other->name, control->name)))) return true;
    }
    return false;
}

static bool fields(const struct forms *forms, size_t index, char *data, bool *sensitive,
                   char error[HTTP_ERROR_SIZE])
{
    size_t length = 0;
    size_t owner = forms->controls[index].owner;
    for (size_t i = 0; i < forms->control_count; ++i) {
        const struct form_control *control = &forms->controls[i];
        if (control->disabled || control->owner != owner) continue;
        const char *value = control->value;
        const char *name = control->name;
        if (!name || !value) goto limit;
        switch (control->type) {
        case CONTROL_UNSUPPORTED:
            if (!*name) continue;
            snprintf(error, HTTP_ERROR_SIZE, "Form contains an unsupported control");
            return false;
        case CONTROL_BUTTON:
        case CONTROL_RESET:
            continue;
        case CONTROL_SUBMIT:
            if (i != index) continue;
            break;
        case CONTROL_CHECK:
            if (control->required && !control->checked) goto required;
            if (!control->checked) continue;
            break;
        case CONTROL_RADIO:
            if (control->required && !checked_radio(forms, control)) goto required;
            if (!control->checked) continue;
            break;
        case CONTROL_SELECT: {
            bool selected = false;
            for (size_t j = 0; j < control->option_count; ++j) {
                const struct form_option *option = &control->options[j];
                if (!option->selected || option->disabled) continue;
                selected |= option->value && (*option->value || control->multiple);
                if (*name && (!option->value || !pair(data, &length, name, option->value))) goto limit;
            }
            if (control->required && !selected) goto required;
            continue;
        }
        case CONTROL_HIDDEN:
            break;
        case CONTROL_PASSWORD:
            if (*name) *sensitive = true;
            /* fall through */
        default:
            if (control->required && !control->readonly && !*value) goto required;
            if (control->type == CONTROL_NUMBER && *value) {
                char *end;
                double number = strtod(value, &end);
                if (end == value || *end || !isfinite(number) ||
                    strspn(value, "-+0123456789.eE") != strlen(value)) {
                    snprintf(error, HTTP_ERROR_SIZE, "A number field contains an invalid value");
                    return false;
                }
            }
            break;
        }
        if (*name && !pair(data, &length, name, value)) goto limit;
    }
    data[length] = 0;
    return true;
required:
    snprintf(error, HTTP_ERROR_SIZE, "A required form field is missing");
    return false;
limit:
    snprintf(error, HTTP_ERROR_SIZE, "Form data exceeds the submission limit");
    return false;
}

bool form_prepare(const struct forms *forms, size_t index, const char *source,
                  struct form_submission *submit, char error[HTTP_ERROR_SIZE])
{
    *submit = (struct form_submission){0};
    if (!forms || index >= forms->control_count) {
        snprintf(error, HTTP_ERROR_SIZE, "Submit button is unavailable");
        return false;
    }
    const struct form_control *button = &forms->controls[index];
    if (button->type != CONTROL_SUBMIT || button->disabled || button->owner >= forms->count) {
        snprintf(error, HTTP_ERROR_SIZE, "Submit button is unavailable");
        return false;
    }
    const struct html_form *form = &forms->items[button->owner];
    if (forms->limited || form->unsupported || button->override || !form->url) {
        snprintf(error, HTTP_ERROR_SIZE, "Unsupported form action, encoding, override or resource limit");
        return false;
    }
    char *url = profile_url(form->url, false);
    if (!url) {
        snprintf(error, HTTP_ERROR_SIZE, "Form requires a safe HTTP or HTTPS action");
        return false;
    }
    char *data = calloc(PAIR_BYTES + 1, 1);
    if (!data) {
        secure_free(url);
        snprintf(error, HTTP_ERROR_SIZE, "Unable to allocate form data");
        return false;
    }
    bool sensitive = false;
    bool ok = fields(forms, index, data, &sensitive, error);
    if (ok && sensitive && (!form->post || !url_https(url))) {
        snprintf(error, HTTP_ERROR_SIZE, "%s", form->post ? "Passwords require HTTPS" :
                 "Password submission via GET blocked: it would place credentials in the URL");
        ok = false;
    }
    if (ok && !form->post) {
        size_t prefix = strcspn(url, "?#");
        const char *fragment = strchr(url, '#');
        size_t length = prefix + strlen(data) + (fragment ? strlen(fragment) : 0) + 1;
        char *target = length <= URL_MAX_LENGTH ? malloc(length + 1) : NULL;
        if (target) {
            memcpy(target, url, prefix);
            target[prefix] = '?';
            size_t encoded_length = strlen(data);
            strcpy(target + prefix + 1, data);
            if (fragment) strcpy(target + prefix + 1 + encoded_length, fragment);
            secure_free(url);
            url = target;
        } else {
            snprintf(error, HTTP_ERROR_SIZE, "Form URL exceeds the address limit");
            ok = false;
        }
    }
    if (ok) {
        submit->url = url;
        submit->cross_origin = !url_same_origin(source, url);
        submit->downgrade = url_https(source) && !url_https(url);
        if (form->post) {
            submit->post = true;
            submit->body = data;
            return true;
        }
    } else {
        secure_free(url);
    }
    secure_clear(data, PAIR_BYTES + 1);
    free(data);
    return ok;
}

void form_submission_free(struct form_submission *submit)
{
    secure_free(submit->url);
    if (submit->body) {
        secure_clear(submit->body, PAIR_BYTES + 1);
        free(submit->body);
    }
    *submit = (struct form_submission){0};
}
