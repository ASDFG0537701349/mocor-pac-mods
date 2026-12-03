#include "html_text.h"
#include "utf8_hebrew.h"
#include <string.h>
#include <ctype.h>

static int ci_starts_with(const char *s, size_t len, const char *lit)
{
    size_t i = 0;
    while (lit[i] != '\0') {
        char a;
        char b;
        if (i >= len) return 0;
        a = (char)tolower((unsigned char)s[i]);
        b = (char)tolower((unsigned char)lit[i]);
        if (a != b) return 0;
        i++;
    }
    return 1;
}

static int ci_eq(const char *a, size_t a_len, const char *lit)
{
    return (strlen(lit) == a_len) && ci_starts_with(a, a_len, lit);
}

static int is_block_tag(const char *tag, size_t len)
{
    static const char *const blocks[] = {
        "p", "div", "br", "hr", "li", "tr", "blockquote", "pre",
        "h1", "h2", "h3", "h4", "h5", "h6", "dt", "dd", "section",
        "article", "header", "footer", "table", "caption"
    };
    size_t i;
    for (i = 0; i < sizeof(blocks) / sizeof(blocks[0]); i++) {
        if (ci_eq(tag, len, blocks[i])) return 1;
    }
    return 0;
}

static int heading_tag_level(const char *tag, size_t len)
{
    if (ci_eq(tag, len, "h1")) return 1;
    if (ci_eq(tag, len, "h2")) return 2;
    if (ci_eq(tag, len, "h3")) return 3;
    if (ci_eq(tag, len, "h4")) return 4;
    return 0;
}

static int decode_entity(const char *p, const char *end, kx_u32 *out_cp, size_t *out_consumed)
{
    const char *semi = p + 1;
    size_t n;

    while (semi < end && (semi - p) < 12 && *semi != ';' && *semi != '<' && *semi != ' ') {
        semi++;
    }
    if (semi >= end || *semi != ';') return 0;
    n = (size_t)(semi - (p + 1));
    *out_consumed = (size_t)(semi - p) + 1;

    if (n > 1 && p[1] == '#') {
        kx_u32 val = 0;
        if (n > 2 && (p[2] == 'x' || p[2] == 'X')) {
            size_t i;
            for (i = 3; i < 1 + n; i++) {
                char c = p[i];
                if (c >= '0' && c <= '9') val = (val << 4) | (kx_u32)(c - '0');
                else if (c >= 'a' && c <= 'f') val = (val << 4) | (kx_u32)(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') val = (val << 4) | (kx_u32)(c - 'A' + 10);
                else return 0;
            }
        } else {
            size_t i;
            for (i = 2; i < 1 + n; i++) {
                if (p[i] < '0' || p[i] > '9') return 0;
                val = val * 10u + (kx_u32)(p[i] - '0');
            }
        }
        *out_cp = val;
        return 1;
    }

    if (ci_eq(p + 1, n, "amp"))    { *out_cp = '&'; return 1; }
    if (ci_eq(p + 1, n, "lt"))     { *out_cp = '<'; return 1; }
    if (ci_eq(p + 1, n, "gt"))     { *out_cp = '>'; return 1; }
    if (ci_eq(p + 1, n, "quot"))   { *out_cp = '"'; return 1; }
    if (ci_eq(p + 1, n, "apos"))   { *out_cp = '\''; return 1; }
    if (ci_eq(p + 1, n, "nbsp"))   { *out_cp = ' '; return 1; }
    if (ci_eq(p + 1, n, "ndash"))  { *out_cp = 0x2013u; return 1; }
    if (ci_eq(p + 1, n, "mdash"))  { *out_cp = 0x2014u; return 1; }
    if (ci_eq(p + 1, n, "hellip")) { *out_cp = 0x2026u; return 1; }
    if (ci_eq(p + 1, n, "laquo"))  { *out_cp = 0x00ABu; return 1; }
    if (ci_eq(p + 1, n, "raquo"))  { *out_cp = 0x00BBu; return 1; }
    if (ci_eq(p + 1, n, "rlm"))    { *out_cp = 0x200Fu; return 1; }
    if (ci_eq(p + 1, n, "lrm"))    { *out_cp = 0x200Eu; return 1; }
    return 0;
}

static void decode_entities_inplace(char *buf, size_t max_len)
{
    char *r = buf;
    char *w = buf;
    char *end = buf + strlen(buf);

    while (r < end && (size_t)(w - buf) + 4 < max_len) {
        if (*r == '&') {
            kx_u32 cp = 0;
            size_t cons = 0;
            if (decode_entity(r, end, &cp, &cons)) {
                int enc = kx_utf8_encode(cp, w);
                w += enc;
                r += cons;
                continue;
            }
        }
        *w++ = *r++;
    }
    *w = '\0';
}

static kx_bool extract_attr(const char *attrs, const char *tag_end,
                            const char *attr_name, char *out, size_t cap)
{
    const char *p = attrs;
    size_t nlen = strlen(attr_name);

    out[0] = '\0';
    while (p < tag_end) {
        while (p < tag_end && isspace((unsigned char)*p)) p++;
        if (p >= tag_end) break;

        if (ci_starts_with(p, (size_t)(tag_end - p), attr_name) &&
            p + nlen < tag_end &&
            (p[nlen] == '=' || isspace((unsigned char)p[nlen]))) {
            const char *q = p + nlen;
            while (q < tag_end && isspace((unsigned char)*q)) q++;
            if (q < tag_end && *q == '=') {
                char quote = 0;
                size_t o = 0;
                q++;
                while (q < tag_end && isspace((unsigned char)*q)) q++;
                if (q < tag_end && (*q == '"' || *q == '\'')) quote = *q++;
                while (q < tag_end) {
                    if (quote) {
                        if (*q == quote) break;
                    } else {
                        if (isspace((unsigned char)*q) || *q == '>') break;
                    }
                    if (o + 1 < cap) out[o++] = *q;
                    q++;
                }
                out[o] = '\0';
                decode_entities_inplace(out, cap);
                return KX_TRUE;
            }
        }
        while (p < tag_end && !isspace((unsigned char)*p)) {
            if (*p == '"' || *p == '\'') {
                char q = *p++;
                while (p < tag_end && *p != q) p++;
                if (p < tag_end) p++;
            } else {
                p++;
            }
        }
    }
    return KX_FALSE;
}

typedef struct {
    html_doc_t *doc;
    int         nl_streak;
    kx_bool     last_was_space;
} parse_out_t;

static void emit_char(parse_out_t *o, char c)
{
    if (o->doc->text_len + 2 >= KIWIX_MAX_TEXT_BYTES) return;
    if (c == '\n') {
        if (o->doc->text_len == 0 || o->nl_streak >= 2) return;
        o->doc->text[o->doc->text_len++] = '\n';
        o->nl_streak++;
        o->last_was_space = KX_TRUE;
        return;
    }
    if (c == ' ' || c == '\t' || c == '\r') {
        if (o->last_was_space || o->doc->text_len == 0) return;
        o->doc->text[o->doc->text_len++] = ' ';
        o->last_was_space = KX_TRUE;
        return;
    }
    o->doc->text[o->doc->text_len++] = c;
    o->nl_streak = 0;
    o->last_was_space = KX_FALSE;
}

static void emit_str(parse_out_t *o, const char *s)
{
    while (*s != '\0') emit_char(o, *s++);
}

kx_bool html_doc_init(html_doc_t *doc)
{
    if (!doc) return KX_FALSE;
    memset(doc, 0, sizeof(*doc));
    doc->text     = (char *)pal_malloc(KIWIX_MAX_TEXT_BYTES);
    doc->links    = (html_link_t *)pal_calloc(KIWIX_MAX_LINKS, sizeof(html_link_t));
    doc->anchors  = (html_anchor_t *)pal_calloc(KIWIX_MAX_ANCHORS, sizeof(html_anchor_t));
    doc->headings = (html_heading_t *)pal_calloc(KIWIX_MAX_HEADINGS, sizeof(html_heading_t));
    doc->lines    = (html_line_t *)pal_calloc(KIWIX_MAX_LINES, sizeof(html_line_t));
    if (!doc->text || !doc->links || !doc->anchors || !doc->headings || !doc->lines) {
        html_doc_free(doc);
        return KX_FALSE;
    }
    return KX_TRUE;
}

void html_doc_free(html_doc_t *doc)
{
    if (!doc) return;
    if (doc->text) pal_free(doc->text);
    if (doc->links) pal_free(doc->links);
    if (doc->anchors) pal_free(doc->anchors);
    if (doc->headings) pal_free(doc->headings);
    if (doc->lines) pal_free(doc->lines);
    memset(doc, 0, sizeof(*doc));
}

static void record_anchor(html_doc_t *doc, const char *id, kx_u32 off)
{
    if (!id || id[0] == '\0' || doc->anchor_count >= KIWIX_MAX_ANCHORS) return;
    strncpy(doc->anchors[doc->anchor_count].id, id, sizeof(doc->anchors[0].id) - 1);
    doc->anchors[doc->anchor_count].id[sizeof(doc->anchors[0].id) - 1] = '\0';
    doc->anchors[doc->anchor_count].text_offset = off;
    doc->anchors[doc->anchor_count].line_idx = 0;
    doc->anchor_count++;
}

void html_doc_parse(html_doc_t *doc,
                    const char *html,
                    size_t html_len,
                    int max_line_px,
                    pal_font_size_t font_size)
{
    const char *p;
    const char *end;
    parse_out_t out;
    int skip_script = 0;
    int skip_style = 0;
    int skip_head = 0;
    int skip_svg = 0;
    kx_bool in_title = KX_FALSE;
    size_t title_pos = 0;
    kx_bool in_link = KX_FALSE;
    char cur_href[KIWIX_MAX_URL];
    kx_u32 cur_link_start = 0;
    int cur_heading_lvl = 0;
    kx_u32 cur_heading_start = 0;

    if (!doc || !doc->text) return;
    doc->text_len = 0;
    doc->link_count = 0;
    doc->anchor_count = 0;
    doc->heading_count = 0;
    doc->line_count = 0;
    doc->html_title[0] = '\0';

    if (!html || html_len == 0) {
        doc->text[0] = '\0';
        return;
    }

    memset(&out, 0, sizeof(out));
    out.doc = doc;
    out.last_was_space = KX_TRUE;
    cur_href[0] = '\0';

    p = html;
    end = html + html_len;

    while (p < end && doc->text_len + 10 < KIWIX_MAX_TEXT_BYTES) {
        if (*p == '<') {
            if ((size_t)(end - p) >= 4 && memcmp(p, "<!--", 4) == 0) {
                const char *c_end = p + 4;
                while (c_end + 2 < end) {
                    if (c_end[0] == '-' && c_end[1] == '-' && c_end[2] == '>') {
                        c_end += 3;
                        break;
                    }
                    c_end++;
                }
                p = (c_end <= end) ? c_end : end;
                continue;
            }

            {
                const char *gt = p + 1;
                kx_bool in_q = KX_FALSE;
                char qc = 0;
                const char *tname;
                size_t tlen;
                kx_bool is_close = KX_FALSE;

                while (gt < end) {
                    if (in_q) {
                        if (*gt == qc) in_q = KX_FALSE;
                    } else {
                        if (*gt == '"' || *gt == '\'') {
                            in_q = KX_TRUE;
                            qc = *gt;
                        } else if (*gt == '>') {
                            break;
                        }
                    }
                    gt++;
                }
                if (gt >= end) break;

                tname = p + 1;
                while (tname < gt && isspace((unsigned char)*tname)) tname++;
                if (tname < gt && *tname == '/') {
                    is_close = KX_TRUE;
                    tname++;
                }
                tlen = 0;
                while (tname + tlen < gt &&
                       !isspace((unsigned char)tname[tlen]) &&
                       tname[tlen] != '/') {
                    tlen++;
                }

                if (ci_eq(tname, tlen, "script")) {
                    if (is_close && skip_script > 0) skip_script--;
                    else if (!is_close) skip_script++;
                } else if (ci_eq(tname, tlen, "style")) {
                    if (is_close && skip_style > 0) skip_style--;
                    else if (!is_close) skip_style++;
                } else if (ci_eq(tname, tlen, "head")) {
                    if (is_close && skip_head > 0) skip_head--;
                    else if (!is_close) skip_head++;
                } else if (ci_eq(tname, tlen, "svg")) {
                    if (is_close && skip_svg > 0) skip_svg--;
                    else if (!is_close) skip_svg++;
                } else if (ci_eq(tname, tlen, "title")) {
                    in_title = !is_close;
                } else if (!skip_script && !skip_style && !skip_head && !skip_svg) {
                    int h_lvl = heading_tag_level(tname, tlen);

                    /* Capture id="..." / name="..." anchor before emitting block text */
                    if (!is_close) {
                        char anchor_id[96];
                        if (extract_attr(tname + tlen, gt, "id", anchor_id, sizeof(anchor_id)) ||
                            extract_attr(tname + tlen, gt, "name", anchor_id, sizeof(anchor_id))) {
                            record_anchor(doc, anchor_id, (kx_u32)doc->text_len);
                        }
                    }

                    if (ci_eq(tname, tlen, "a")) {
                        if (!is_close) {
                            if (extract_attr(tname + tlen, gt, "href",
                                             cur_href, sizeof(cur_href)) &&
                                cur_href[0] != '\0') {
                                in_link = KX_TRUE;
                                cur_link_start = (kx_u32)doc->text_len;
                            }
                        } else if (in_link) {
                            if (doc->text_len > cur_link_start &&
                                doc->link_count < KIWIX_MAX_LINKS) {
                                html_link_t *lnk = &doc->links[doc->link_count++];
                                size_t lbl_len = doc->text_len - cur_link_start;
                                if (lbl_len >= KIWIX_MAX_TITLE) lbl_len = KIWIX_MAX_TITLE - 1;
                                lnk->text_start = cur_link_start;
                                lnk->text_end   = (kx_u32)doc->text_len;
                                lnk->first_line = -1;
                                strncpy(lnk->href, cur_href, KIWIX_MAX_URL - 1);
                                lnk->href[KIWIX_MAX_URL - 1] = '\0';
                                memcpy(lnk->label, doc->text + cur_link_start, lbl_len);
                                lnk->label[lbl_len] = '\0';
                            }
                            in_link = KX_FALSE;
                            cur_href[0] = '\0';
                        }
                    } else if (is_block_tag(tname, tlen)) {
                        if (is_close && cur_heading_lvl > 0 && h_lvl == cur_heading_lvl) {
                            if (doc->text_len > cur_heading_start &&
                                doc->heading_count < KIWIX_MAX_HEADINGS) {
                                html_heading_t *hd = &doc->headings[doc->heading_count++];
                                size_t hlen = doc->text_len - cur_heading_start;
                                if (hlen >= sizeof(hd->title)) hlen = sizeof(hd->title) - 1;
                                hd->level = (kx_u8)cur_heading_lvl;
                                hd->text_offset = cur_heading_start;
                                hd->line_idx = 0;
                                memcpy(hd->title, doc->text + cur_heading_start, hlen);
                                hd->title[hlen] = '\0';
                            }
                            cur_heading_lvl = 0;
                        }
                        emit_char(&out, '\n');
                        if (!is_close && ci_eq(tname, tlen, "li")) {
                            emit_str(&out, "\xE2\x80\xA2 "); /* UTF-8 bullet */
                        } else if (!is_close && ci_eq(tname, tlen, "blockquote")) {
                            emit_str(&out, "> ");
                        } else if (!is_close && ci_eq(tname, tlen, "hr")) {
                            emit_str(&out, "--------\n");
                        } else if (!is_close && h_lvl > 0) {
                            char prefix[4];
                            prefix[0] = '#';
                            prefix[1] = (char)('0' + h_lvl);
                            prefix[2] = ' ';
                            prefix[3] = '\0';
                            emit_str(&out, prefix);
                            cur_heading_lvl = h_lvl;
                            cur_heading_start = (kx_u32)doc->text_len;
                        }
                        if (is_close && h_lvl > 0) {
                            emit_char(&out, '\n');
                        }
                    } else if (ci_eq(tname, tlen, "td") || ci_eq(tname, tlen, "th")) {
                        if (!is_close) emit_str(&out, " ");
                        else emit_str(&out, " | ");
                    }
                }
                p = gt + 1;
                continue;
            }
        }

        if (in_title && !skip_script && !skip_style) {
            if (title_pos + 1 < sizeof(doc->html_title)) {
                char c = *p;
                if (c != '\n' && c != '\r') {
                    doc->html_title[title_pos++] = c;
                    doc->html_title[title_pos] = '\0';
                }
            }
        }

        if (skip_script || skip_style || skip_head || skip_svg) {
            p++;
            continue;
        }

        if (*p == '&') {
            kx_u32 cp = 0;
            size_t cons = 0;
            if (decode_entity(p, end, &cp, &cons)) {
                char u8[8];
                int enc = kx_utf8_encode(cp, u8);
                int i;
                for (i = 0; i < enc; i++) emit_char(&out, u8[i]);
                p += cons;
                continue;
            }
        }

        if (*p == '\n' || *p == '\r' || *p == '\t') {
            emit_char(&out, ' ');
        } else {
            emit_char(&out, *p);
        }
        p++;
    }

    doc->text[doc->text_len] = '\0';
    decode_entities_inplace(doc->html_title, sizeof(doc->html_title));
    html_doc_rewrap(doc, max_line_px, font_size);
}

static int find_line_for_offset(const html_doc_t *doc, kx_u32 text_off)
{
    int lo = 0;
    int hi = doc->line_count - 1;
    int best = 0;

    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        if (doc->lines[mid].offset <= text_off) {
            best = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return best;
}

void html_doc_rewrap(html_doc_t *doc, int max_line_px, pal_font_size_t font_size)
{
    size_t pos = 0;
    int i;

    if (!doc || !doc->text) return;
    doc->line_count = 0;
    if (max_line_px < 40) max_line_px = 40;

    for (i = 0; i < doc->link_count; i++) doc->links[i].first_line = -1;

    while (pos < doc->text_len && doc->line_count < KIWIX_MAX_LINES) {
        kx_u8 h_lvl = 0;
        kx_u8 is_quote = 0;
        size_t line_start = pos;
        size_t cur = pos;
        size_t last_space = 0;
        kx_bool have_space = KX_FALSE;
        size_t line_end = pos;

        if (doc->text[cur] == '\n') {
            html_line_t *ln = &doc->lines[doc->line_count++];
            ln->offset = (kx_u32)cur;
            ln->len = 0;
            ln->heading_level = 0;
            ln->is_quote = 0;
            ln->is_rtl = KX_FALSE;
            ln->first_link = -1;
            ln->link_count = 0;
            pos = cur + 1;
            continue;
        }

        if (cur + 3 <= doc->text_len &&
            doc->text[cur] == '#' &&
            doc->text[cur + 1] >= '1' && doc->text[cur + 1] <= '4' &&
            doc->text[cur + 2] == ' ') {
            h_lvl = (kx_u8)(doc->text[cur + 1] - '0');
            line_start += 3;
            cur += 3;
        } else if (cur + 2 <= doc->text_len &&
                   doc->text[cur] == '>' && doc->text[cur + 1] == ' ') {
            is_quote = 1;
            line_start += 2;
            cur += 2;
        }

        while (cur < doc->text_len && doc->text[cur] != '\n') {
            const char *next = kx_utf8_next(doc->text + cur,
                                            doc->text + doc->text_len,
                                            NULL);
            size_t next_off = (size_t)(next - doc->text);
            int px = pal_lcd_measure_utf8_px(doc->text + line_start,
                                             (int)(next_off - line_start),
                                             font_size,
                                             h_lvl > 0 ? KX_TRUE : KX_FALSE);
            if (px > max_line_px && cur > line_start) {
                if (have_space && last_space > line_start) {
                    line_end = last_space;
                    pos = last_space + 1;
                } else {
                    line_end = cur;
                    pos = cur;
                }
                goto commit_line;
            }
            if (doc->text[cur] == ' ') {
                last_space = cur;
                have_space = KX_TRUE;
            }
            cur = next_off;
        }

        line_end = cur;
        pos = (cur < doc->text_len && doc->text[cur] == '\n') ? (cur + 1) : cur;

commit_line:
        {
            html_line_t *ln = &doc->lines[doc->line_count];
            kx_i16 first_lnk = -1;
            kx_u8 lnk_cnt = 0;
            int k;

            ln->offset = (kx_u32)line_start;
            ln->len = (kx_u16)(line_end - line_start);
            ln->heading_level = h_lvl;
            ln->is_quote = is_quote;
            ln->is_rtl = kx_utf8_has_hebrew(doc->text + line_start, (int)ln->len);

            for (k = 0; k < doc->link_count; k++) {
                kx_u32 ls = doc->links[k].text_start;
                kx_u32 le = doc->links[k].text_end;
                if (le > (kx_u32)line_start && ls < (kx_u32)line_end) {
                    if (first_lnk < 0) first_lnk = (kx_i16)k;
                    if (lnk_cnt < 255) lnk_cnt++;
                    if (doc->links[k].first_line < 0) {
                        doc->links[k].first_line = doc->line_count;
                    }
                }
            }
            ln->first_link = first_lnk;
            ln->link_count = lnk_cnt;
            doc->line_count++;
        }
    }

    for (i = 0; i < doc->anchor_count; i++) {
        doc->anchors[i].line_idx = find_line_for_offset(doc, doc->anchors[i].text_offset);
    }
    for (i = 0; i < doc->heading_count; i++) {
        doc->headings[i].line_idx = find_line_for_offset(doc, doc->headings[i].text_offset);
    }
}

static kx_bool anchor_eq_relaxed(const char *a, const char *b)
{
    size_t i = 0;
    while (a[i] != '\0' && b[i] != '\0') {
        char ca = a[i];
        char cb = b[i];
        if (ca == '_') ca = ' ';
        if (cb == '_') cb = ' ';
        if (ca != cb) return KX_FALSE;
        i++;
    }
    return (a[i] == '\0' && b[i] == '\0') ? KX_TRUE : KX_FALSE;
}

int html_doc_find_anchor_line(const html_doc_t *doc, const char *fragment)
{
    int i;
    if (!doc || !fragment || fragment[0] == '\0') return -1;
    for (i = 0; i < doc->anchor_count; i++) {
        if (strcmp(doc->anchors[i].id, fragment) == 0 ||
            anchor_eq_relaxed(doc->anchors[i].id, fragment)) {
            return doc->anchors[i].line_idx;
        }
    }
    /* Fallback: match heading title */
    for (i = 0; i < doc->heading_count; i++) {
        if (anchor_eq_relaxed(doc->headings[i].title, fragment)) {
            return doc->headings[i].line_idx;
        }
    }
    return -1;
}

int html_doc_find_text(const html_doc_t *doc,
                       const char *query_utf8,
                       html_find_hit_t *out_hits,
                       int max_hits)
{
    int qlen;
    int off = 0;
    int count = 0;

    if (!doc || !doc->text || !query_utf8 || !out_hits || max_hits <= 0) return 0;
    qlen = (int)strlen(query_utf8);
    if (qlen <= 0) return 0;

    while (count < max_hits) {
        int found = kx_utf8_find_ci(doc->text, (int)doc->text_len, query_utf8, qlen, off);
        if (found < 0) break;
        out_hits[count].text_offset = (kx_u32)found;
        out_hits[count].line_idx = find_line_for_offset(doc, (kx_u32)found);
        count++;
        off = found + qlen;
    }
    return count;
}
