#include "html.h"
#include "url.h"
#include "utils.h"

#include <limits.h>
#include <libxml/HTMLparser.h>
#include <stdlib.h>
#include <string.h>

bool html_is(const xmlNode *node, const char *name)
{
    return node->type == XML_ELEMENT_NODE && xmlStrEqual(node->name, BAD_CAST name);
}

static const char *header_encoding(const char *content_type, char *encoding, size_t capacity)
{
    const char *parameter = strchr(content_type, ';');
    while (parameter) {
        ++parameter;
        while (text_space((unsigned char)*parameter)) {
            ++parameter;
        }
        const char *name = parameter;
        while (*parameter && *parameter != ';' && *parameter != '=' &&
               !text_space((unsigned char)*parameter)) {
            ++parameter;
        }
        size_t name_size = (size_t)(parameter - name);
        while (text_space((unsigned char)*parameter)) {
            ++parameter;
        }
        if (*parameter == '=') {
            ++parameter;
            while (text_space((unsigned char)*parameter)) {
                ++parameter;
            }
            const char *value = parameter;
            if (*parameter == '"') {
                value = ++parameter;
                while (*parameter && *parameter != '"') {
                    ++parameter;
                }
            } else {
                while (*parameter && *parameter != ';' && !text_space((unsigned char)*parameter)) {
                    ++parameter;
                }
            }
            size_t size = (size_t)(parameter - value);
            if (name_size == 7 && ascii_equal(name, "charset", 7) && size && size < capacity) {
                memcpy(encoding, value, size);
                encoding[size] = '\0';
                return encoding;
            }
        }
        parameter = strchr(parameter, ';');
    }
    return NULL;
}

/* libxml2 may discard ESC before rendering can recognize the rest of a sequence. */
static size_t sanitize_utf8(const unsigned char *body, size_t length, unsigned char *clean)
{
    const unsigned char *end = body + length;
    size_t used = 0;
    while (body < end) {
        const unsigned char *character;
        size_t size = safe_character(&body, end, &character);
        if (size) {
            memcpy(clean + used, character, size);
            used += size;
        }
    }
    return used;
}

static xmlParserInputPtr deny_external_entity(const char *url, const char *id, xmlParserCtxtPtr context)
{
    (void)url;
    (void)id;
    (void)context;
    return NULL;
}

static bool find_base(xmlNode *node, size_t depth, const char *final_url, char **base)
{
    if (depth > HTML_MAX_DEPTH) {
        return true;
    }
    for (; node && !*base; node = node->next) {
        if (html_is(node, "base") && xmlHasProp(node, BAD_CAST "href")) {
            xmlChar *href = xmlGetProp(node, BAD_CAST "href");
            if (!href) {
                return false;
            }
            enum url_status status = url_resolve(final_url, (const char *)href, base);
            xmlFree(href);
            if (status == URL_NO_MEMORY) {
                return false;
            }
        }
        if (html_is(node, "head") || html_is(node, "html")) {
            if (!find_base(node->children, depth + 1, final_url, base)) {
                return false;
            }
        }
    }
    return true;
}

/* Bound traversal work before building any derived document structures. */
static bool within_budget(const xmlNode *node, unsigned depth, size_t *remaining)
{
    if (depth > HTML_MAX_DEPTH) return false;
    for (; node; node = node->next) {
        if (!*remaining) return false;
        --*remaining;
        if (node->children && !within_budget(node->children, depth + 1, remaining)) return false;
    }
    return true;
}

bool html_parse(const unsigned char *body, size_t length, const char *content_type,
                const char *final_url, struct html_document *document)
{
    *document = (struct html_document){0};
    if (!length) {
        return true;
    }
    if (length > INT_MAX) {
        return false;
    }

    bool only_space = true;
    for (size_t index = 0; index < length; ++index) {
        if (!text_space(body[index])) {
            only_space = false;
            break;
        }
    }
    if (only_space) {
        return true;
    }

    htmlParserCtxtPtr parser = htmlNewParserCtxt();
    if (!parser) {
        return false;
    }
    char charset[64];
    const char *encoding = header_encoding(content_type, charset, sizeof(charset));
    if (encoding && xmlParseCharEncoding(encoding) == XML_CHAR_ENCODING_ERROR) {
        xmlCharEncodingHandlerPtr handler = xmlFindCharEncodingHandler(encoding);
        if (!handler) {
            encoding = NULL;
        } else {
            xmlCharEncCloseFunc(handler);
        }
    }
    bool valid_utf8 = utf8_valid(body, length);
    if (!encoding && valid_utf8) {
        encoding = "UTF-8";
    }

    unsigned char *clean = NULL;
    if (valid_utf8 && encoding && xmlParseCharEncoding(encoding) == XML_CHAR_ENCODING_UTF8 &&
        (memchr(body, '\x1b', length) || memchr(body, '\xc2', length))) {
        clean = malloc(length);
        if (!clean) {
            htmlFreeParserCtxt(parser);
            return false;
        }
        length = sanitize_utf8(body, length, clean);
        body = clean;
    }

    if (!length) {
        free(clean);
        htmlFreeParserCtxt(parser);
        return true;
    }

    /* The CLI parses a single document at a time. Restore libxml2's loader afterward. */
    xmlExternalEntityLoader previous = xmlGetExternalEntityLoader();
    xmlSetExternalEntityLoader(deny_external_entity);
    document->tree = htmlCtxtReadMemory(parser, (const char *)body, (int)length, final_url, encoding,
                                        HTML_PARSE_RECOVER | HTML_PARSE_NONET | HTML_PARSE_NOERROR |
                                        HTML_PARSE_NOWARNING | HTML_PARSE_COMPACT);
    xmlSetExternalEntityLoader(previous);
    free(clean);
    htmlFreeParserCtxt(parser);
    if (!document->tree) {
        return false;
    }

    size_t remaining = HTML_MAX_NODES;
    xmlNode *root = xmlDocGetRootElement(document->tree);
    if (!within_budget(root, 0, &remaining) ||
        !find_base(root, 0, final_url, &document->base_url)) {
        html_document_free(document);
        return false;
    }
    return true;
}

void html_document_free(struct html_document *document)
{
    xmlFreeDoc(document->tree);
    free(document->base_url);
    *document = (struct html_document){0};
}
