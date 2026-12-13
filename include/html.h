#ifndef WABAEL_HTML_H
#define WABAEL_HTML_H

#include <libxml/tree.h>
#include <stdbool.h>
#include <stddef.h>

#define HTML_MAX_DEPTH 128u
#define HTML_MAX_NODES 200000u

struct html_document {
    xmlDocPtr tree;
    char *base_url;
};

/* The caller retains its input. An initialized document owns its tree and base. */
bool html_parse(const unsigned char *body, size_t length, const char *content_type,
                const char *final_url, struct html_document *document);
void html_document_free(struct html_document *document);
bool html_is(const xmlNode *node, const char *name);

#endif
