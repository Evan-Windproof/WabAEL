#include "page.h"
#include "utils.h"
#include "cookies.h"

#include <stdlib.h>
#include <string.h>

static bool media_type_is(const char *header, const char *type)
{
    while (text_space((unsigned char)*header)) {
        ++header;
    }
    size_t length = strcspn(header, ";");
    while (length && text_space((unsigned char)header[length - 1])) {
        --length;
    }
    return length == strlen(type) && ascii_equal(header, type, length);
}

bool page_render(FILE *output, struct rendered_page *page, const struct http_response *response,
                 char error[HTTP_ERROR_SIZE])
{
    if (media_type_is(response->content_type, "text/plain")) {
        if (render_plain(output, page, response->body, response->length)) {
            return true;
        }
        snprintf(error, HTTP_ERROR_SIZE, "unable to render plain text");
        return false;
    }

    if (media_type_is(response->content_type, "text/html") ||
        media_type_is(response->content_type, "application/xhtml+xml")) {
        struct html_document document;
        if (!html_parse(response->body, response->length, response->content_type, response->url,
                        &document)) {
            snprintf(error, HTTP_ERROR_SIZE, "unable to parse HTML document");
            return false;
        }
        bool rendered = render_html(output, page, &document, response->url);
        html_document_free(&document);
        if (!rendered) {
            snprintf(error, HTTP_ERROR_SIZE, "unable to render HTML document within resource limits");
        }
        return rendered;
    }

    if (!response->length && !*response->content_type) {
        return true;
    }

    if (*response->content_type) {
        snprintf(error, HTTP_ERROR_SIZE, "unsupported response type: %s", response->content_type);
    } else {
        snprintf(error, HTTP_ERROR_SIZE, "unsupported response type (missing Content-Type)");
    }
    return false;
}

struct browser_page *page_create(struct http_response *response, char error[HTTP_ERROR_SIZE])
{
    struct browser_page *page = calloc(1, sizeof(*page));
    if (!page) {
        snprintf(error, HTTP_ERROR_SIZE, "unable to allocate page");
        return NULL;
    }
    if (!page_render(NULL, &page->document, response, error)) {
        page_free(page);
        return NULL;
    }
    page->url = response->url;
    response->url = NULL;
    page->status = response->status;
    page->https = response->https;
    page->meta = response->meta;
    page->cookie_epoch = cookies_generation();
    return page;
}

size_t page_memory(const struct browser_page *page)
{
    const struct rendered_page *doc = &page->document;
    /* Reserve edit growth up front so a keystroke cannot exceed the page budget. */
    size_t forms = 0;
    if (doc->forms) {
        forms = sizeof(*doc->forms) + doc->forms->bytes +
                doc->forms->item_capacity * sizeof(struct html_form) +
                doc->forms->control_capacity * sizeof(struct form_control);
        for (size_t i = 0; i < doc->forms->count; ++i) {
            const char *url = doc->forms->items[i].url;
            if (url) forms += strlen(url) + 1;
        }
        for (size_t i = 0; i < doc->forms->control_count; ++i) {
            const struct form_control *control = &doc->forms->controls[i];
            bool editable = control->type == CONTROL_TEXT || control->type == CONTROL_NUMBER ||
                            control->type == CONTROL_PASSWORD || control->type == CONTROL_AREA;
            if (editable) forms += FORM_VALUE_LIMIT + 1;
            else if (control->initial) forms += strlen(control->initial) + 1;
        }
    }
    return forms + sizeof(*page) + (page->url ? strlen(page->url) + 1 : 0) +
           doc->text_capacity + doc->span_capacity * sizeof(*doc->spans) +
           doc->link_capacity * sizeof(*doc->links) + doc->link_bytes +
           doc->anchor_capacity * sizeof(*doc->anchors) + doc->anchor_bytes;
}

void page_free(struct browser_page *page)
{
    if (page) {
        secure_free(page->url);
        rendered_page_free(&page->document);
        free(page);
    }
}
