#include "render.h"
#include "url.h"
#include "utils.h"

#include <curl/curl.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct list {
    bool ordered;
    long number;
};

struct row {
    size_t cells;
};

#define PAGE_TEXT_LIMIT (24u * 1024u * 1024u)
#define PAGE_SPAN_LIMIT (8u * 1024u * 1024u / sizeof(struct render_span))

struct renderer {
    FILE *output;
    struct rendered_page *page;
    unsigned style;
    size_t text_writes;
    const char *base;
    const xmlNode **links;
    size_t link_count;
    size_t link_capacity;
    struct list *list;
    struct row *row;
    unsigned indent;
    unsigned breaks;
    unsigned separation;
    bool in_cell;
    bool item_marker;
    bool space;
    bool written;
    bool failed;
};

static bool append_page(struct rendered_page *page, const unsigned char *text,
                        size_t length, unsigned style)
{
    if (length > PAGE_TEXT_LIMIT - page->length) {
        return false;
    }
    size_t end = page->length + length;
    if (end > page->text_capacity) {
        size_t capacity = page->text_capacity ? page->text_capacity : 4096;
        while (capacity < end) {
            capacity *= 2;
        }
        if (capacity > PAGE_TEXT_LIMIT) {
            capacity = PAGE_TEXT_LIMIT;
        }
        unsigned char *buffer = realloc(page->text, capacity);
        if (!buffer) {
            return false;
        }
        page->text = buffer;
        page->text_capacity = capacity;
    }

    if (style != RENDER_NORMAL) {
        struct render_span *last = page->span_count ? &page->spans[page->span_count - 1] : NULL;
        if (last && last->end == page->length && last->style == style) {
            last->end = (uint32_t)end;
        } else {
            if (page->span_count == page->span_capacity) {
                if (page->span_capacity >= PAGE_SPAN_LIMIT) {
                    return false;
                }
                size_t capacity = page->span_capacity ? page->span_capacity * 2 : 64;
                if (capacity > PAGE_SPAN_LIMIT) {
                    capacity = PAGE_SPAN_LIMIT;
                }
                struct render_span *spans = realloc(page->spans, capacity * sizeof(*spans));
                if (!spans) {
                    return false;
                }
                page->spans = spans;
                page->span_capacity = capacity;
            }
            page->spans[page->span_count++] = (struct render_span){
                (uint32_t)page->length, (uint32_t)end, style
            };
        }
    }

    memcpy(page->text + page->length, text, length);
    page->length = end;
    return true;
}

static bool emit_chunk(void *context, const unsigned char *data, size_t length)
{
    struct renderer *render = context;
    return render->output ? fwrite(data, 1, length, render->output) == length
                          : append_page(render->page, data, length, render->style);
}

static void emit(struct renderer *render, const void *data, size_t length)
{
    if (!render->failed && !emit_chunk(render, data, length)) {
        render->failed = true;
    }
}

static void newline(struct renderer *render)
{
    emit(render, "\n", 1);
    if (render->breaks < 2) {
        ++render->breaks;
    }
}

static void separate(struct renderer *render, unsigned lines)
{
    if (render->in_cell) {
        render->space = true;
        return;
    }
    if (render->separation < lines) {
        render->separation = lines;
    }
    render->space = false;
}

static void put(struct renderer *render, const void *data, size_t length)
{
    if (render->written) {
        while (render->breaks < render->separation) {
            newline(render);
        }
    }
    if (!render->written || render->breaks) {
        for (unsigned index = 0; index < render->indent; ++index) {
            emit(render, " ", 1);
        }
    } else if (render->space) {
        emit(render, " ", 1);
    }

    render->separation = 0;
    render->breaks = 0;
    render->space = false;
    render->written = true;
    render->item_marker = false;
    ++render->text_writes;
    emit(render, data, length);
}

static void literal(struct renderer *render, const char *value)
{
    put(render, value, strlen(value));
}

static void write_text(struct renderer *render, const xmlChar *text, bool preserve)
{
    if (!text) {
        return;
    }
    const unsigned char *input = text;
    const unsigned char *end = input + strlen((const char *)text);
    while (!render->failed && input < end) {
        const unsigned char *character;
        size_t size = safe_character(&input, end, &character);
        if (!size) {
            continue;
        }
        if (size == 1 && text_space(*character)) {
            if (!preserve) {
                render->space = true;
                continue;
            }
            if (*character == '\r' || *character == '\n') {
                if (*character == '\r' && input < end && *input == '\n') {
                    ++input;
                }
                if (render->in_cell) {
                    render->space = true;
                } else {
                    if (render->written) {
                        while (render->breaks < render->separation) {
                            newline(render);
                        }
                    }
                    render->separation = 0;
                    render->written = true;
                    newline(render);
                }
                continue;
            }
            if (*character == '\f' || *character == '\v') {
                character = (const unsigned char *)" ";
            }
        }
        put(render, character, size);
    }
}

static bool has_tag(const xmlNode *node, const char *const *names)
{
    for (; *names; ++names) {
        if (html_is(node, *names)) {
            return true;
        }
    }
    return false;
}

static const xmlNode *document_title(const xmlNode *root)
{
    for (const xmlNode *head = root->children; head; head = head->next) {
        if (!html_is(head, "head")) {
            continue;
        }
        for (const xmlNode *node = head->children; node; node = node->next) {
            if (html_is(node, "title")) {
                return node;
            }
        }
    }
    return NULL;
}

static enum url_status link_url(const struct renderer *render, const xmlNode *node, char **resolved)
{
    if (!xmlHasProp(node, BAD_CAST "href")) {
        return URL_INVALID;
    }
    xmlChar *href = xmlGetProp(node, BAD_CAST "href");
    if (!href) {
        return URL_NO_MEMORY;
    }
    enum url_status status = url_resolve(render->base, (const char *)href, resolved);
    xmlFree(href);
    return status;
}

static bool remember_link(struct renderer *render, const xmlNode *node)
{
    char *resolved = NULL;
    enum url_status status = link_url(render, node, &resolved);
    if (status != URL_OK) {
        render->failed = status == URL_NO_MEMORY;
        return false;
    }
    curl_free(resolved);

    if (render->link_count == render->link_capacity) {
        if (render->link_capacity > SIZE_MAX / sizeof(*render->links) / 2) {
            render->failed = true;
            return false;
        }
        size_t capacity = render->link_capacity ? render->link_capacity * 2 : 16;
        const xmlNode **links = realloc(render->links, capacity * sizeof(*links));
        if (!links) {
            render->failed = true;
            return false;
        }
        render->links = links;
        render->link_capacity = capacity;
    }
    render->links[render->link_count++] = node;
    return true;
}

static void link_marker(struct renderer *render, size_t number)
{

    char marker[32];
    snprintf(marker, sizeof(marker), "[%zu]", number);
    render->space = true;
    literal(render, marker);
}

static long list_number(const xmlNode *node, const char *name, long fallback, bool *failed)
{
    if (!xmlHasProp(node, BAD_CAST name)) {
        return fallback;
    }
    xmlChar *value = xmlGetProp(node, BAD_CAST name);
    if (!value) {
        *failed = true;
        return fallback;
    }
    char *end;
    const char *start = (const char *)value;
    long number = strtol(start, &end, 10);
    if (end == start) {
        number = fallback;
    } else {
        while (text_space((unsigned char)*end)) {
            ++end;
        }
        if (*end) {
            number = fallback;
        }
    }
    xmlFree(value);
    return number;
}

static void walk(struct renderer *render, const xmlNode *node, unsigned depth, bool preserve);

static void render_list(struct renderer *render, const xmlNode *node, unsigned depth, bool preserve)
{
    struct list *parent = render->list;
    struct list list = {.ordered = html_is(node, "ol"), .number = 1};
    if (list.ordered) {
        list.number = list_number(node, "start", 1, &render->failed);
    }

    separate(render, parent ? 1 : 2);
    unsigned indent = render->indent;
    if (parent) {
        render->indent += 2;
    }
    render->list = &list;
    walk(render, node->children, depth + 1, preserve);
    render->list = parent;
    render->indent = indent;
    separate(render, parent ? 1 : 2);
}

static void render_item(struct renderer *render, const xmlNode *node, unsigned depth, bool preserve)
{
    separate(render, 1);
    if (render->list && render->list->ordered) {
        long number = list_number(node, "value", render->list->number, &render->failed);
        char marker[32];
        snprintf(marker, sizeof(marker), "%ld.", number);
        literal(render, marker);
        render->list->number = number < LONG_MAX ? number + 1 : LONG_MAX;
    } else {
        literal(render, "-");
    }
    render->space = true;
    render->item_marker = true;
    walk(render, node->children, depth + 1, preserve);
    render->item_marker = false;
    separate(render, 1);
}

static void render_row(struct renderer *render, const xmlNode *node, unsigned depth, bool preserve)
{
    struct row row = {0};
    struct row *parent = render->row;
    render->row = &row;
    separate(render, 1);
    walk(render, node->children, depth + 1, preserve);
    if (row.cells) {
        render->space = true;
        literal(render, "|");
    }
    render->row = parent;
    separate(render, 1);
}

static void render_cell(struct renderer *render, const xmlNode *node, unsigned depth, bool preserve)
{
    bool enclosing_cell = render->in_cell;
    if (render->row && !enclosing_cell) {
        render->space = render->row->cells++ > 0;
        literal(render, "|");
        render->space = true;
    }
    render->in_cell = true;
    walk(render, node->children, depth + 1, preserve);
    render->in_cell = enclosing_cell;
}

static const char *const headings[] = {"h1", "h2", "h3", "h4", "h5", "h6", NULL};
static const char *const containers[] = {
    "div", "main", "article", "section", "nav", "header", "footer", "aside", NULL
};

static bool anchor_card(const xmlNode *node)
{
    if (!node || !html_is(node, "a") || !xmlHasProp(node, BAD_CAST "href")) {
        return false;
    }
    for (const xmlNode *child = node->children; child; child = child->next) {
        if (html_is(child, "time") || html_is(child, "p") ||
            has_tag(child, headings) || has_tag(child, containers)) {
            return true;
        }
    }
    return false;
}

static const xmlNode *adjacent_content(const xmlNode *node, bool forward)
{
    node = forward ? node->next : node->prev;
    for (; node; node = forward ? node->next : node->prev) {
        if (node->type == XML_COMMENT_NODE) {
            continue;
        }
        if (node->type == XML_TEXT_NODE && node->content) {
            const xmlChar *text = node->content;
            while (text_space(*text)) {
                ++text;
            }
            if (!*text) {
                continue;
            }
        }
        break;
    }
    return node;
}

/* Consecutive dated or block-structured links in a container act as entries.
 * Plain anchors, including adjacent links inside prose, stay inline. */
static bool card_link(const xmlNode *node)
{
    return node->parent && has_tag(node->parent, containers) && anchor_card(node) &&
           (anchor_card(adjacent_content(node, false)) || anchor_card(adjacent_content(node, true)));
}

static void render_element(struct renderer *render, const xmlNode *node, unsigned depth, bool preserve)
{
    static const char *const ignored[] = {
        "head", "title", "script", "style", "iframe", "svg", "canvas", "video",
        "audio", "object", "embed", "template", NULL
    };
    static const char *const blocks[] = {
        "p", "pre", "table", "blockquote", "address", "figure", "figcaption",
        "details", "summary", "dl", "dt", "dd", NULL
    };

    if (has_tag(node, ignored)) {
        return;
    }
    if (html_is(node, "br")) {
        if (render->in_cell) {
            render->space = true;
        } else {
            if (render->written && render->separation < 2) {
                newline(render);
            }
            render->space = false;
        }
    } else if (html_is(node, "hr")) {
        separate(render, 2);
        literal(render, "----------------");
        separate(render, 2);
    } else if (html_is(node, "img")) {
        xmlChar *alt = xmlGetProp(node, BAD_CAST "alt");
        write_text(render, alt, preserve);
        xmlFree(alt);
    } else if (html_is(node, "ul") || html_is(node, "ol")) {
        render_list(render, node, depth, preserve);
    } else if (html_is(node, "li")) {
        render_item(render, node, depth, preserve);
    } else if (html_is(node, "tr") && !render->in_cell) {
        render_row(render, node, depth, preserve);
    } else if (html_is(node, "th") || html_is(node, "td")) {
        render_cell(render, node, depth, preserve);
    } else {
        bool heading = has_tag(node, headings);
        bool anchor = html_is(node, "a");
        bool block = heading || has_tag(node, containers) || has_tag(node, blocks) ||
                     (anchor && card_link(node));
        bool quote = html_is(node, "blockquote");
        if (block && !render->item_marker) {
            separate(render, 2);
        }
        if (quote) {
            render->indent += 2;
        }
        unsigned previous_style = render->style;
        bool code = html_is(node, "pre") || html_is(node, "code");
        bool linked = anchor && remember_link(render, node);
        size_t number = render->link_count;
        if (heading) {
            render->style |= RENDER_HEADING;
        }
        if (code) {
            render->style |= RENDER_CODE;
        }
        if (linked) {
            render->style |= RENDER_LINK;
        }
        size_t before = render->text_writes;
        walk(render, node->children, depth + 1, preserve || code);
        if (linked && !render->failed) {
            unsigned pending = render->separation;
            if (render->text_writes != before && !render->breaks) {
                render->separation = 0;
            }
            link_marker(render, number);
            if (pending) {
                separate(render, pending);
            }
        }
        render->style = previous_style;
        if (quote) {
            render->indent -= 2;
        }
        if (block) {
            separate(render, 2);
        }
    }
}

static void walk(struct renderer *render, const xmlNode *node, unsigned depth, bool preserve)
{
    if (depth > HTML_MAX_DEPTH) {
        return;
    }
    for (; node && !render->failed; node = node->next) {
        if (node->type == XML_TEXT_NODE || node->type == XML_CDATA_SECTION_NODE) {
            write_text(render, node->content, preserve);
        } else if (node->type == XML_ELEMENT_NODE) {
            render_element(render, node, depth, preserve);
        }
    }
}

static void write_links(struct renderer *render)
{
    if (!render->link_count || render->failed) {
        return;
    }
    separate(render, 2);
    render->style = RENDER_HEADING;
    literal(render, "Links:");
    render->style = RENDER_LINK;
    for (size_t index = 0; index < render->link_count && !render->failed; ++index) {
        char *url = NULL;
        if (link_url(render, render->links[index], &url) != URL_OK) {
            render->failed = true;
            break;
        }
        separate(render, 1);
        char marker[32];
        snprintf(marker, sizeof(marker), "[%zu] ", index + 1);
        literal(render, marker);
        render->failed = render->failed || !filter_safe_text(emit_chunk, render, url, strlen(url));
        curl_free(url);
    }
}

bool render_html(FILE *output, struct rendered_page *page,
                 const struct html_document *document, const char *final_url)
{
    if (!document->tree) {
        return true;
    }
    const xmlNode *root = xmlDocGetRootElement(document->tree);
    if (!root) {
        return true;
    }

    struct renderer render = {
        .output = output,
        .page = page,
        .base = document->base_url ? document->base_url : final_url
    };
    const xmlNode *title = document_title(root);
    if (title) {
        render.style = RENDER_HEADING;
        walk(&render, title->children, 0, false);
        render.style = RENDER_NORMAL;
        separate(&render, 2);
    }
    walk(&render, root, 0, false);
    write_links(&render);
    if (render.written && !render.breaks) {
        newline(&render);
    }
    free(render.links);
    return !render.failed;
}

bool render_plain(FILE *output, struct rendered_page *page, const void *data, size_t length)
{
    struct renderer render = {.output = output, .page = page};
    return filter_safe_text(emit_chunk, &render, data, length);
}

void rendered_page_free(struct rendered_page *page)
{
    free(page->text);
    free(page->spans);
    *page = (struct rendered_page){0};
}
