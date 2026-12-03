#ifndef HTML_TEXT_H
#define HTML_TEXT_H

#include "kiwix_types.h"
#include "kiwix_config.h"
#include "pal.h"

/*
 * Upgraded HTML-to-Text Parser, Multi-Link Extractor, TOC, Anchor Resolver,
 * and Find-in-Page Search Engine for 240x320 screens.
 */

typedef struct {
    kx_u32 text_start;
    kx_u32 text_end;
    char   href[KIWIX_MAX_URL];
    char   label[KIWIX_MAX_TITLE];
    int    first_line;
} html_link_t;

typedef struct {
    kx_u32 text_offset;
    int    line_idx;
    char   id[96];
} html_anchor_t;

typedef struct {
    kx_u8  level;        /* 1..4 for h1..h4 */
    kx_u32 text_offset;
    int    line_idx;
    char   title[128];
} html_heading_t;

typedef struct {
    kx_u32 text_offset;
    int    line_idx;
} html_find_hit_t;

typedef struct {
    kx_u32  offset;
    kx_u16  len;
    kx_u8   heading_level; /* 0 = body, 1..4 = h1..h4 */
    kx_u8   is_quote;
    kx_bool is_rtl;
    kx_i16  first_link;    /* Index of first link on this line, or -1 */
    kx_u8   link_count;    /* Number of links overlapping this line */
} html_line_t;

typedef struct {
    char           *text;
    size_t          text_len;
    html_link_t    *links;
    int             link_count;
    html_anchor_t  *anchors;
    int             anchor_count;
    html_heading_t *headings;
    int             heading_count;
    html_line_t    *lines;
    int             line_count;
    char            html_title[KIWIX_MAX_TITLE];
} html_doc_t;

kx_bool html_doc_init(html_doc_t *doc);
void    html_doc_free(html_doc_t *doc);

void html_doc_parse(html_doc_t *doc,
                    const char *html,
                    size_t html_len,
                    int max_line_px,
                    pal_font_size_t font_size);

void html_doc_rewrap(html_doc_t *doc, int max_line_px, pal_font_size_t font_size);

/* Resolves #fragment to a wrapped line index, or -1 if not found */
int html_doc_find_anchor_line(const html_doc_t *doc, const char *fragment);

/* Find-in-Page: returns total matches stored in out_hits */
int html_doc_find_text(const html_doc_t *doc,
                       const char *query_utf8,
                       html_find_hit_t *out_hits,
                       int max_hits);

#endif /* HTML_TEXT_H */
