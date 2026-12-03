/* EPUB engine v2 — ZIP + container.xml + OPF spine + NCX/EPUB3-nav TOC + XHTML->text.
 * Works chapter-by-chapter: only the current chapter is decompressed in RAM.
 * No global/static mutable data (code runs from the firmware image). */
#include "epub.h"
#include "inflate.h"
#include "util.h"

/* Byte loads only: the phone runs with ARM alignment checking ON (SCTLR.A=1). ZIP records sit at
 * arbitrary offsets; a merged unaligned ldr/ldrh here was the v2/v3 open crash (data abort -> reboot).
 * build_v2.py compiles with -mno-unaligned-access and asserts these stay ldrb. */
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int sfs_read_at(SFS_HANDLE h, uint32_t off, void *buf, uint32_t len) {
    uint32_t got = 0;
    if (FN_SFS_SetFilePointer(h, (int64_t)off, SFS_SEEK_BEGIN) != 0) return -1;
    if (FN_SFS_ReadFile(h, buf, len, &got, NULL) != 0) return -1;
    return (got == len) ? 0 : -1;
}

/* case-insensitive FNV-1a over an ASCII/UTF-8 path */
static uint32_t path_hash(const char *s) {
    uint32_t h = 0x811C9DC5u;
    for (; *s; s++) {
        uint8_t c = (uint8_t)*s;
        if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + 32);
        h ^= c; h *= 0x01000193u;
    }
    return h;
}

typedef struct {
    uint32_t local_off;
    uint32_t comp_size;
    uint32_t uncomp_size;
    uint16_t method;
} zip_loc_t;

/* Normalise a ZIP path: base_dir + rel, resolve '.', '..', strip #frag/?query */
static void norm_zip_path(const char *base_dir, const char *rel, char *out, size_t cap) {
    char combined[256];
    combined[0] = 0;
    if (rel[0] == '/') {
        k_strlcpy(combined, rel + 1, sizeof(combined));
    } else {
        size_t bl = k_strlen(base_dir);
        k_strlcpy(combined, base_dir, sizeof(combined));
        if (bl > 0 && combined[bl - 1] != '/' && bl + 1 < sizeof(combined)) {
            combined[bl++] = '/';
            combined[bl] = 0;
        }
        size_t cl = k_strlen(combined);
        if (cl < sizeof(combined)) k_strlcpy(combined + cl, rel, sizeof(combined) - cl);
    }
    for (size_t i = 0; combined[i]; i++) {
        if (combined[i] == '#' || combined[i] == '?') { combined[i] = 0; break; }
        if (combined[i] == '\\') combined[i] = '/';
    }
    const char *segs[24];
    int nseg = 0;
    char *p = combined;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        char *start = p;
        while (*p && *p != '/') p++;
        if (*p) *p++ = 0;
        if (k_strcmp(start, ".") == 0) continue;
        if (k_strcmp(start, "..") == 0) { if (nseg > 0) nseg--; }
        else if (nseg < 24) segs[nseg++] = start;
    }
    size_t pos = 0;
    for (int i = 0; i < nseg; i++) {
        if (i > 0 && pos + 1 < cap) out[pos++] = '/';
        size_t sl = k_strlen(segs[i]);
        for (size_t j = 0; j < sl && pos + 1 < cap; j++) out[pos++] = segs[i][j];
    }
    out[pos] = 0;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode(char *s) {
    char *r = s, *w = s;
    while (*r) {
        if (r[0] == '%' && r[1] && r[2]) {
            int h = hex_val(r[1]), l = hex_val(r[2]);
            if (h >= 0 && l >= 0) { *w++ = (char)((h << 4) | l); r += 3; continue; }
        }
        *w++ = *r++;
    }
    *w = 0;
}

int epub_zip_find(const uint8_t *cd, uint32_t cd_size, const char *target,
                  uint32_t *local_off, uint32_t *comp_sz, uint32_t *uncomp_sz, uint16_t *method) {
    uint32_t pos = 0;
    size_t tlen = k_strlen(target);
    while (pos + 46 <= cd_size) {
        if (rd32(cd + pos) != 0x02014B50u) break;
        uint16_t fn_len = rd16(cd + pos + 28);
        uint16_t ex_len = rd16(cd + pos + 30);
        uint16_t cm_len = rd16(cd + pos + 32);
        if (pos + 46 + fn_len > cd_size) break;
        if (fn_len == tlen && k_strncasecmp((const char *)(cd + pos + 46), target, fn_len) == 0) {
            if (method)    *method    = rd16(cd + pos + 10);
            if (comp_sz)   *comp_sz   = rd32(cd + pos + 20);
            if (uncomp_sz) *uncomp_sz = rd32(cd + pos + 24);
            if (local_off) *local_off = rd32(cd + pos + 42);
            return 0;
        }
        pos += 46 + fn_len + ex_len + cm_len;
    }
    return -1;
}

static int zip_find_entry(const uint8_t *cd, uint32_t cd_size, const char *target, zip_loc_t *out) {
    return epub_zip_find(cd, cd_size, target, &out->local_off, &out->comp_size, &out->uncomp_size, &out->method);
}

uint8_t *epub_zip_extract(SFS_HANDLE h, uint32_t fsize, uint32_t local_off, uint32_t comp_sz,
                          uint32_t uncomp_sz, uint16_t method, uint32_t max_out, uint32_t *out_len, uint8_t *trunc) {
    uint8_t lhdr[30];
    if (trunc) *trunc = 0;
    if (local_off > fsize || fsize - local_off < 30) return NULL;
    if (sfs_read_at(h, local_off, lhdr, 30) != 0) return NULL;
    if (rd32(lhdr) != 0x04034B50u) return NULL;
    uint32_t data_off = local_off + 30 + rd16(lhdr + 26) + rd16(lhdr + 28);
    if (data_off > fsize || comp_sz > fsize - data_off) return NULL;
    if (comp_sz > EPUB_MAX_COMP_SZ && max_out <= EPUB_MAX_COMP_SZ) return NULL;

    uint32_t out_cap = uncomp_sz;
    if (out_cap == 0 || out_cap > max_out) { out_cap = max_out; }
    if (uncomp_sz > max_out && trunc) *trunc = 1;

    if (method == 0) {
        uint32_t rlen = (comp_sz < out_cap) ? comp_sz : out_cap;
        uint8_t *out = (uint8_t *)os_alloc(rlen + 1);
        if (!out) return NULL;
        if (sfs_read_at(h, data_off, out, rlen) != 0) { os_free(out); return NULL; }
        out[rlen] = 0;
        if (out_len) *out_len = rlen;
        return out;
    }
    if (method == 8) {
        uint8_t *comp = (uint8_t *)os_alloc(comp_sz + 4);
        if (!comp) return NULL;
        if (sfs_read_at(h, data_off, comp, comp_sz) != 0) { os_free(comp); return NULL; }
        uint8_t *out = (uint8_t *)os_alloc(out_cap + 1);
        if (!out) { os_free(comp); return NULL; }
        uint32_t got = 0;
        int rc = raw_inflate(comp, comp_sz, out, out_cap, &got);
        os_free(comp);
        if (rc == -2 && trunc) *trunc = 1;           /* output full: keep what we have */
        if (got == 0 || (rc != 0 && rc != -2 && got < 16)) { os_free(out); return NULL; }
        out[got] = 0;
        if (out_len) *out_len = got;
        return out;
    }
    return NULL;   /* unsupported compression */
}

static uint8_t *zip_extract(SFS_HANDLE h, uint32_t fsize, const zip_loc_t *loc, uint32_t max_out,
                            uint32_t *out_len, uint8_t *trunc) {
    return epub_zip_extract(h, fsize, loc->local_off, loc->comp_size, loc->uncomp_size, loc->method, max_out, out_len, trunc);
}

int epub_xml_get_attr(const char *tag, const char *tag_end, const char *attr, char *out, size_t cap) {
    size_t alen = k_strlen(attr);
    const char *p = tag;
    while (p < tag_end) {
        /* attribute must start after whitespace so "id" does not match "idref" or "xml:id" tails */
        if ((p == tag || p[-1] == ' ' || p[-1] == '\t' || p[-1] == '\n' || p[-1] == '\r') &&
            (size_t)(tag_end - p) > alen + 2 && k_strncasecmp(p, attr, alen) == 0) {
            const char *q = p + alen;
            while (q < tag_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
            if (q < tag_end && *q == '=') {
                q++;
                while (q < tag_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
                if (q < tag_end && (*q == '"' || *q == '\'')) {
                    char quote = *q++;
                    size_t i = 0;
                    while (q < tag_end && *q != quote) { if (i + 1 < cap) out[i++] = *q; q++; }
                    out[i] = 0;
                    return 0;
                }
            }
        }
        p++;
    }
    return -1;
}

static int xml_get_attr(const char *tag, const char *tag_end, const char *attr, char *out, size_t cap) {
    return epub_xml_get_attr(tag, tag_end, attr, out, cap);
}

/* Decode entity after '&'. Writes up to 4 UTF-8 bytes. */
int epub_decode_entity(const char **src, const char *end, char *out);
static int decode_entity(const char **src, const char *end, char *out) {
    return epub_decode_entity(src, end, out);
}
int epub_decode_entity(const char **src, const char *end, char *out) {
    const char *p = *src;
    const char *semi = NULL;
    for (int k = 0; k < 10 && p + k < end; k++) {
        if (p[k] == ';') { semi = p + k; break; }
        if (p[k] == '<' || p[k] == ' ' || p[k] == '\n') break;
    }
    if (!semi) { out[0] = '&'; return 1; }
    size_t len = (size_t)(semi - p);
    *src = semi + 1;
    uint32_t cp = 0;
    if (len >= 2 && p[0] == '#') {
        if (p[1] == 'x' || p[1] == 'X') {
            for (size_t i = 2; i < len; i++) { int v = hex_val(p[i]); if (v < 0) { cp = 0; break; } cp = (cp << 4) | (uint32_t)v; }
        } else {
            for (size_t i = 1; i < len; i++) { if (p[i] < '0' || p[i] > '9') { cp = 0; break; } cp = cp * 10 + (uint32_t)(p[i] - '0'); }
        }
    } else if (len == 4 && k_strncasecmp(p, "nbsp", 4) == 0) cp = ' ';
    else if (len == 3 && k_strncasecmp(p, "amp", 3) == 0)  cp = '&';
    else if (len == 2 && k_strncasecmp(p, "lt", 2) == 0)   cp = '<';
    else if (len == 2 && k_strncasecmp(p, "gt", 2) == 0)   cp = '>';
    else if (len == 4 && k_strncasecmp(p, "quot", 4) == 0) cp = '"';
    else if (len == 4 && k_strncasecmp(p, "apos", 4) == 0) cp = '\'';
    else if (len == 5 && k_strncasecmp(p, "mdash", 5) == 0) cp = 0x2014;
    else if (len == 5 && k_strncasecmp(p, "ndash", 5) == 0) cp = 0x2013;
    else if (len == 6 && k_strncasecmp(p, "hellip", 6) == 0) cp = 0x2026;
    else if (len == 5 && k_strncasecmp(p, "laquo", 5) == 0) cp = 0x00AB;
    else if (len == 5 && k_strncasecmp(p, "raquo", 5) == 0) cp = 0x00BB;
    else if (len == 5 && (k_strncasecmp(p, "ldquo", 5) == 0 || k_strncasecmp(p, "rdquo", 5) == 0)) cp = '"';
    else if (len == 5 && (k_strncasecmp(p, "lsquo", 5) == 0 || k_strncasecmp(p, "rsquo", 5) == 0)) cp = '\'';
    else if (len == 3 && (k_strncasecmp(p, "lrm", 3) == 0 || k_strncasecmp(p, "rlm", 3) == 0)) cp = 0;
    else cp = ' ';
    if (cp == 0) return 0;
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp <= 0xFFFF) {
        out[0] = (char)(0xE0 | (cp >> 12)); out[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = ' ';
    return 1;
}

/* Copy inner text of an element, dropping nested tags, decoding entities, collapsing spaces */
static void copy_inner_text(const char *s, const char *e, char *out, size_t cap) {
    size_t o = 0;
    int sp = 0;
    while (s < e && o + 5 < cap) {
        if (*s == '<') { while (s < e && *s != '>') s++; if (s < e) s++; sp = (o > 0); continue; }
        if (*s == '&') {
            s++;
            char eb[8];
            int n = decode_entity(&s, e, eb);
            for (int k = 0; k < n && o + 1 < cap; k++) out[o++] = eb[k];
            continue;
        }
        if (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t') { sp = (o > 0); s++; continue; }
        if (sp) { out[o++] = ' '; sp = 0; }
        out[o++] = *s++;
    }
    out[o] = 0;
}

typedef struct {
    char id[48];
    char href[128];
} opf_item_t;

/* scratch strings for OPF parsing (heap, keeps the MMI task stack small) */
typedef struct {
    char base_dir[128], ncx_href[128], nav_href[128], tdir[128];
    char id[48], href[128], mtype[64], props[48], idref[48];
} opf_tmp_t;

static void assign_title(epub_book_t *book, const char *dir, const char *src, const char *label) {
    char full[160];
    char tmp[128];
    k_strlcpy(tmp, src, sizeof(tmp));
    url_decode(tmp);
    norm_zip_path(dir, tmp, full, sizeof(full));
    uint32_t hh = path_hash(full);
    for (uint16_t ci = 0; ci < book->chapter_count; ci++) {
        if (book->chapters[ci].href_hash == hh && book->chapters[ci].title[0] == 0) {
            k_strlcpy(book->chapters[ci].title, label, sizeof(book->chapters[ci].title));
            break;
        }
    }
}

/* count case-insensitive occurrences of needle in a NUL-terminated buffer */
static uint32_t count_ci(const char *hay, const char *needle) {
    uint32_t n = 0;
    size_t nl = k_strlen(needle);
    for (const char *p = k_stristr(hay, needle); p; p = k_stristr(p + nl, needle)) n++;
    return n;
}

/* chapter table sized to the book (was a fixed 400 x 80 B = 32 KB block) */
int epub_alloc_chapters(epub_book_t *book, uint32_t want) {
    if (want == 0) want = 1;
    if (want > EPUB_MAX_CHAPTERS) want = EPUB_MAX_CHAPTERS;
    if (book->chapters) os_free(book->chapters);
    book->chapters = (epub_chapter_t *)os_alloc(want * sizeof(epub_chapter_t));
    if (!book->chapters) { book->chapter_cap = 0; return -1; }
    k_memset(book->chapters, 0, want * sizeof(epub_chapter_t));
    book->chapter_cap = (uint16_t)want;
    return 0;
}

static int alloc_chapters(epub_book_t *book, uint32_t want) {
    return epub_alloc_chapters(book, want);
}

static void dir_of(const char *path, char *out, size_t cap) {
    k_strlcpy(out, path, cap);
    char *ls = NULL;
    for (char *s = out; *s; s++) if (*s == '/') ls = s;
    if (ls) *(ls + 1) = 0; else out[0] = 0;
}

static void parse_toc_ncx(epub_book_t *book, const char *ncx_dir, const char *np, const char *ne) {
    char label[64];
    while (np < ne) {
        const char *pt = k_stristr(np, "<navPoint");
        if (!pt || pt >= ne) break;
        const char *nxt = k_stristr(pt + 9, "<navPoint");
        const char *lim = (nxt && nxt < ne) ? nxt : ne;
        label[0] = 0;
        const char *tx = k_stristr(pt, "<text");
        if (tx && tx < lim) {
            while (tx < lim && *tx != '>') tx++;
            if (tx < lim) {
                tx++;
                const char *txe = k_stristr(tx, "</text");
                if (txe && txe < lim) copy_inner_text(tx, txe, label, sizeof(label));
            }
        }
        const char *ct = k_stristr(pt, "<content");
        if (ct && ct < lim && label[0]) {
            const char *cte = ct;
            while (cte < lim && *cte != '>') cte++;
            char src[128];
            if (xml_get_attr(ct, cte, "src", src, sizeof(src)) == 0 && src[0]) assign_title(book, ncx_dir, src, label);
        }
        np = pt + 9;
    }
}

/* EPUB3 navigation document: <nav epub:type="toc"> ... <a href="x.xhtml">Title</a> */
static void parse_toc_nav(epub_book_t *book, const char *nav_dir, const char *np, const char *ne) {
    char label[64];
    const char *toc = k_stristr(np, "toc");   /* start near the toc nav if present */
    if (toc && toc < ne) { while (toc > np && *toc != '<') toc--; np = toc; }
    while (np < ne) {
        const char *a = k_stristr(np, "<a");
        if (!a || a >= ne) break;
        if (a[2] != ' ' && a[2] != '\t' && a[2] != '\n' && a[2] != '\r') { np = a + 2; continue; }
        const char *gt = a;
        while (gt < ne && *gt != '>') gt++;
        if (gt >= ne) break;
        const char *ae = k_stristr(gt, "</a");
        if (!ae || ae >= ne) break;
        char href[128];
        if (xml_get_attr(a, gt, "href", href, sizeof(href)) == 0 && href[0]) {
            copy_inner_text(gt + 1, ae, label, sizeof(label));
            if (label[0]) assign_title(book, nav_dir, href, label);
        }
        np = ae + 3;
    }
}

static __attribute__((noinline)) void parse_opf(epub_book_t *book, const uint8_t *cd, uint32_t cd_size, const char *opf_path,
                      const char *opf_xml, uint32_t opf_len) {
    opf_tmp_t *T = (opf_tmp_t *)os_alloc(sizeof(opf_tmp_t));
    if (!T) return;
    k_memset(T, 0, sizeof(*T));
    char *base_dir = T->base_dir;
    dir_of(opf_path, base_dir, sizeof(T->base_dir));

    const char *t1 = k_stristr(opf_xml, "<dc:title");
    if (t1) {
        const char *gt = t1;
        while (*gt && *gt != '>') gt++;
        if (*gt == '>') {
            gt++;
            const char *end = k_stristr(gt, "</");
            if (end && end > gt) copy_inner_text(gt, end, book->book_title, sizeof(book->book_title));
        }
    }

    /* manifest table sized to the book (was a fixed 300 x 176 B = 52 KB block) */
    uint32_t max_items = count_ci(opf_xml, "<item ") + count_ci(opf_xml, "<opf:item ");
    if (max_items > 300) max_items = 300;
    if (max_items == 0) { os_free(T); return; }
    uint32_t nrefs = count_ci(opf_xml, "<itemref") + count_ci(opf_xml, "<opf:itemref");
    if (nrefs == 0) { os_free(T); return; }
    if (!book->chapters && alloc_chapters(book, nrefs) != 0) { os_free(T); return; }
    opf_item_t *items = (opf_item_t *)os_alloc(max_items * sizeof(opf_item_t));
    if (!items) { os_free(T); return; }
    uint32_t nitems = 0;
    char *ncx_href = T->ncx_href, *nav_href = T->nav_href;

    const char *p = opf_xml;
    const char *end = opf_xml + opf_len;
    while (p < end) {
        const char *lt = p;
        while (lt < end && *lt != '<') lt++;
        if (lt >= end) break;
        const char *gt = lt + 1;
        while (gt < end && *gt != '>') gt++;
        if (gt >= end) break;

        if (lt + 5 < gt && (k_strncasecmp(lt + 1, "item ", 5) == 0 || k_strncasecmp(lt + 1, "opf:item ", 9) == 0)) {
            char *id = T->id, *href = T->href, *mtype = T->mtype, *props = T->props;
            id[0] = href[0] = mtype[0] = props[0] = 0;
            xml_get_attr(lt, gt, "id", id, sizeof(T->id));
            xml_get_attr(lt, gt, "href", href, sizeof(T->href));
            xml_get_attr(lt, gt, "media-type", mtype, sizeof(T->mtype));
            xml_get_attr(lt, gt, "properties", props, sizeof(T->props));
            url_decode(href);
            if (k_stristr(mtype, "ncx") || k_ends_with_ci(href, ".ncx")) norm_zip_path(base_dir, href, ncx_href, sizeof(T->ncx_href));
            if (k_stristr(props, "nav")) norm_zip_path(base_dir, href, nav_href, sizeof(T->nav_href));
            if (id[0] && href[0] && nitems < max_items) {
                k_strlcpy(items[nitems].id, id, sizeof(items[nitems].id));
                norm_zip_path(base_dir, href, items[nitems].href, sizeof(items[nitems].href));
                nitems++;
            }
        } else if (lt + 8 < gt && (k_strncasecmp(lt + 1, "itemref ", 8) == 0 || k_strncasecmp(lt + 1, "opf:itemref ", 12) == 0)) {
            char *idref = T->idref;
            idref[0] = 0;
            if (xml_get_attr(lt, gt, "idref", idref, sizeof(T->idref)) == 0 && idref[0]) {
                for (uint32_t j = 0; j < nitems; j++) {
                    if (k_strcmp(items[j].id, idref) != 0) continue;
                    if (book->chapter_count < book->chapter_cap) {
                        zip_loc_t loc;
                        if (zip_find_entry(cd, cd_size, items[j].href, &loc) == 0) {
                            epub_chapter_t *ch = &book->chapters[book->chapter_count++];
                            k_memset(ch, 0, sizeof(*ch));
                            ch->href_hash   = path_hash(items[j].href);
                            ch->local_off   = loc.local_off;
                            ch->comp_size   = loc.comp_size;
                            ch->uncomp_size = loc.uncomp_size;
                            ch->method      = loc.method;
                        }
                    }
                    break;
                }
            }
        }
        p = gt + 1;
    }
    os_free(items);

    if (book->chapter_count == 0) { os_free(T); return; }
    /* TOC: NCX (EPUB2) first, then EPUB3 nav for anything still untitled */
    const char *srcs[2] = { ncx_href, nav_href };
    for (int k = 0; k < 2; k++) {
        if (!srcs[k][0]) continue;
        zip_loc_t tl;
        if (zip_find_entry(cd, cd_size, srcs[k], &tl) != 0) continue;
        uint32_t tlen = 0;
        uint8_t *doc = zip_extract(book->file_handle, book->file_size, &tl, 64 * 1024, &tlen, NULL);
        if (!doc) continue;
        char *tdir = T->tdir;
        dir_of(srcs[k], tdir, sizeof(T->tdir));
        if (k == 0) parse_toc_ncx(book, tdir, (const char *)doc, (const char *)doc + tlen);
        else        parse_toc_nav(book, tdir, (const char *)doc, (const char *)doc + tlen);
        os_free(doc);
    }
    os_free(T);
}

static void set_title_from_path(epub_book_t *book, const uint16_t *wpath) {
    const uint16_t *last = wpath;
    for (const uint16_t *s = wpath; *s; s++) if (*s == '\\' || *s == '/') last = s + 1;
    k_wstr_to_utf8(book->book_title, sizeof(book->book_title), last);
    size_t tl = k_strlen(book->book_title);
    if (tl > 5 && k_ends_with_ci(book->book_title, ".epub")) book->book_title[tl - 5] = 0;
    else if (tl > 4 && k_ends_with_ci(book->book_title, ".pdf")) book->book_title[tl - 4] = 0;
}

int epub_find_eocd(SFS_HANDLE h, uint32_t fsize, uint32_t *cd_off_out, uint32_t *cd_sz_out) {
    if (fsize < 22) return -1;
    uint32_t tail_sz = (fsize > 8192u) ? 8192u : fsize;
    uint8_t *tail = (uint8_t *)os_alloc(tail_sz);
    if (!tail) return -2;
    if (sfs_read_at(h, fsize - tail_sz, tail, tail_sz) != 0) { os_free(tail); return -1; }
    int32_t eocd = -1;
    for (int32_t i = (int32_t)tail_sz - 22; i >= 0; i--) {
        if (tail[i] == 0x50 && tail[i + 1] == 0x4B && tail[i + 2] == 0x05 && tail[i + 3] == 0x06) { eocd = i; break; }
    }
    if (eocd < 0) { os_free(tail); return -1; }
    uint32_t cd_size = rd32(tail + eocd + 12);
    uint32_t cd_off  = rd32(tail + eocd + 16);
    os_free(tail);
    if (cd_size < 46 || cd_size > 192 * 1024 || cd_off > fsize || cd_size > fsize - cd_off) return -1;
    *cd_off_out = cd_off;
    *cd_sz_out  = cd_size;
    return 0;
}

int epub_open(epub_book_t *book, const uint16_t *wpath, epub_stage_fn cb, void *ctx) {
    k_memset(book, 0, sizeof(*book));

    if (cb) cb(ctx, 11);
    SFS_HANDLE h = FN_SFS_CreateFile(wpath, SFS_MODE_READ_EXIST, 0, 0);
    if (!h) return EPUB_ERR_OPEN;
    book->file_handle = h;

    if (cb) cb(ctx, 12);
    uint32_t fsize = 0;
    if (FN_SFS_GetFileSize(h, &fsize) != 0 || fsize == 0) { epub_close(book); return EPUB_ERR_NOT_ZIP; }
    book->file_size = fsize;

    uint8_t hd[1024];
    uint32_t hn = fsize < sizeof(hd) ? fsize : sizeof(hd);
    if (sfs_read_at(h, 0, hd, hn) != 0) { epub_close(book); return EPUB_ERR_OPEN; }

    /* 1. PDF (%PDF- in first 1 KB) */
    for (uint32_t i = 0; i + 5 <= hn; i++) {
        if (hd[i] == '%' && hd[i + 1] == 'P' && hd[i + 2] == 'D' && hd[i + 3] == 'F' && hd[i + 4] == '-') {
            book->fmt = DOC_FMT_PDF;
            int rc = pdf_open(book, h, fsize, cb, ctx);
            if (rc != EPUB_OK) { epub_close(book); return rc; }
            set_title_from_path(book, wpath);
            return EPUB_OK;
        }
    }

    /* 2. Legacy Word DOC (OLE2 Compound Binary: D0 CF 11 E0 A1 B1 1A E1) */
    if (hn >= 8 && hd[0] == 0xD0 && hd[1] == 0xCF && hd[2] == 0x11 && hd[3] == 0xE0 &&
        hd[4] == 0xA1 && hd[5] == 0xB1 && hd[6] == 0x1A && hd[7] == 0xE1) {
        int rc = doc_open(book, DOC_FMT_DOC, h, fsize, cb, ctx);
        if (rc != EPUB_OK) { epub_close(book); return rc; }
        set_title_from_path(book, wpath);
        return EPUB_OK;
    }

    /* 3. RTF ({\rtf) */
    if (hn >= 5 && hd[0] == '{' && hd[1] == '\\' && hd[2] == 'r' && hd[3] == 't' && hd[4] == 'f') {
        int rc = doc_open(book, DOC_FMT_RTF, h, fsize, cb, ctx);
        if (rc != EPUB_OK) { epub_close(book); return rc; }
        set_title_from_path(book, wpath);
        return EPUB_OK;
    }

    /* 4. ZIP container? Could be EPUB or DOCX */
    if (!(hn >= 2 && hd[0] == 0x50 && hd[1] == 0x4B)) {
        if (k_wstr_ends_with_ci(wpath, ".pdf") || k_wstr_ends_with_ci(wpath, ".epub") ||
            k_wstr_ends_with_ci(wpath, ".docx") || k_wstr_ends_with_ci(wpath, ".rtf")) {
            epub_close(book);
            return EPUB_ERR_NOT_ZIP;
        }
        /* 5. HTML/FB2 or plain TXT */
        uint8_t fmt = DOC_FMT_TXT;
        if (k_wstr_ends_with_ci(wpath, ".html") || k_wstr_ends_with_ci(wpath, ".htm") ||
            k_wstr_ends_with_ci(wpath, ".xhtml") || k_wstr_ends_with_ci(wpath, ".fb2")) {
            fmt = DOC_FMT_HTML;
        } else if (hn >= 5) {
            for (uint32_t i = 0; i + 5 <= hn && i < 64; i++) {
                if (hd[i] == '<' && (k_strncasecmp((const char *)(hd + i), "<html", 5) == 0 ||
                                      k_strncasecmp((const char *)(hd + i), "<!doc", 5) == 0 ||
                                      k_strncasecmp((const char *)(hd + i), "<Fict", 5) == 0)) {
                    fmt = DOC_FMT_HTML; break;
                }
            }
        }
        int rc = doc_open(book, fmt, h, fsize, cb, ctx);
        if (rc != EPUB_OK) { epub_close(book); return rc; }
        set_title_from_path(book, wpath);
        return EPUB_OK;
    }

    if (cb) cb(ctx, 13);
    uint32_t cd_off = 0, cd_size = 0;
    int erc = epub_find_eocd(h, fsize, &cd_off, &cd_size);
    if (erc == -2) { epub_close(book); return EPUB_ERR_NO_MEM; }
    if (erc != 0) { epub_close(book); return EPUB_ERR_NOT_ZIP; }

    if (cb) cb(ctx, 14);
    uint8_t *cd = (uint8_t *)os_alloc(cd_size);
    if (!cd) { epub_close(book); return EPUB_ERR_NO_MEM; }
    if (sfs_read_at(h, cd_off, cd, cd_size) != 0 || rd32(cd) != 0x02014B50u) {
        os_free(cd); epub_close(book); return EPUB_ERR_NOT_ZIP;
    }

    /* Check if ZIP is actually a DOCX (has word/document.xml) */
    if (epub_zip_find(cd, cd_size, "word/document.xml", NULL, NULL, NULL, NULL) == 0) {
        os_free(cd);
        int rc = doc_open(book, DOC_FMT_DOCX, h, fsize, cb, ctx);
        if (rc != EPUB_OK) { epub_close(book); return rc; }
        set_title_from_path(book, wpath);
        return EPUB_OK;
    }
    book->fmt = DOC_FMT_EPUB;

    if (cb) cb(ctx, 15);
    char opf_path[128];
    opf_path[0] = 0;
    zip_loc_t cloc;
    if (zip_find_entry(cd, cd_size, "META-INF/container.xml", &cloc) == 0) {
        uint32_t clen = 0;
        uint8_t *cxml = zip_extract(h, fsize, &cloc, 32768, &clen, NULL);
        if (cxml) {
            /* note: "<rootfile" would first match the "<rootfiles>" wrapper; anchor on the attribute */
            const char *fp = k_stristr((const char *)cxml, "full-path");
            if (fp) {
                const char *rf = fp, *re = fp;
                while (rf > (const char *)cxml && *rf != '<') rf--;
                while (*re && *re != '>') re++;
                xml_get_attr(rf, re, "full-path", opf_path, sizeof(opf_path));
                url_decode(opf_path);
            }
            os_free(cxml);
        }
    }
    if (opf_path[0]) {
        if (cb) cb(ctx, 16);
        zip_loc_t oloc;
        if (zip_find_entry(cd, cd_size, opf_path, &oloc) == 0) {
            uint32_t olen = 0;
            uint8_t *oxml = zip_extract(h, fsize, &oloc, 96 * 1024, &olen, NULL);
            if (oxml) {
                if (cb) cb(ctx, 17);
                parse_opf(book, cd, cd_size, opf_path, (const char *)oxml, olen);
                os_free(oxml);
            }
        }
    }

    /* Fallback: no usable spine -> every (x)html file in archive order */
    if (book->chapter_count == 0) {
        if (cb) cb(ctx, 18);
        if (book->chapters) { os_free(book->chapters); book->chapters = NULL; book->chapter_cap = 0; }
        uint32_t nhtml = 0;
        for (uint32_t q = 0; q + 46 <= cd_size && rd32(cd + q) == 0x02014B50u; ) {
            uint16_t fl = rd16(cd + q + 28);
            if (q + 46 + fl > cd_size) break;
            nhtml++;
            q += 46 + fl + rd16(cd + q + 30) + rd16(cd + q + 32);
        }
        if (alloc_chapters(book, nhtml) != 0) { os_free(cd); epub_close(book); return EPUB_ERR_NO_MEM; }
        uint32_t pos = 0;
        while (pos + 46 <= cd_size && book->chapter_count < book->chapter_cap) {
            if (rd32(cd + pos) != 0x02014B50u) break;
            uint16_t fn_len = rd16(cd + pos + 28);
            uint16_t ex_len = rd16(cd + pos + 30);
            uint16_t cm_len = rd16(cd + pos + 32);
            if (pos + 46 + fn_len > cd_size) break;
            if (fn_len > 4 && fn_len < 127) {
                char *fn = opf_path;            /* reuse: OPF path is no longer needed here */
                k_memcpy(fn, cd + pos + 46, fn_len);
                fn[fn_len] = 0;
                if (k_ends_with_ci(fn, ".xhtml") || k_ends_with_ci(fn, ".html") || k_ends_with_ci(fn, ".htm")) {
                    epub_chapter_t *ch = &book->chapters[book->chapter_count++];
                    k_memset(ch, 0, sizeof(*ch));
                    ch->href_hash   = path_hash(fn);
                    ch->method      = rd16(cd + pos + 10);
                    ch->comp_size   = rd32(cd + pos + 20);
                    ch->uncomp_size = rd32(cd + pos + 24);
                    ch->local_off   = rd32(cd + pos + 42);
                }
            }
            pos += 46 + fn_len + ex_len + cm_len;
        }
    }
    os_free(cd);

    if (book->chapter_count == 0) { epub_close(book); return EPUB_ERR_NO_CONTENT; }

    for (uint16_t i = 0; i < book->chapter_count; i++) {
        uint32_t u = book->chapters[i].uncomp_size;
        if (u > EPUB_MAX_CHAPTER_SZ) u = EPUB_MAX_CHAPTER_SZ;
        book->total_uncomp += u ? u : 1;
    }

    if (book->book_title[0] == 0) set_title_from_path(book, wpath);
    return EPUB_OK;
}

void epub_close(epub_book_t *book) {
    if (book->pdf)         pdf_close(book);
    if (book->doc_ctx)     doc_close(book);
    if (book->clean_utf8)  { os_free(book->clean_utf8); book->clean_utf8 = NULL; }
    if (book->lines)       { os_free(book->lines);      book->lines = NULL; }
    if (book->chapters)    { os_free(book->chapters);   book->chapters = NULL; }
    if (book->file_handle) { FN_SFS_CloseFile(book->file_handle); book->file_handle = 0; }
    book->chapter_count = 0;
    book->chapter_cap = 0;
    book->line_count = 0;
    book->max_lines = 0;
    book->clean_len = 0;
}

static int is_block_tag(const char *t, size_t len) {
    if (len == 1 && (t[0] == 'p' || t[0] == 'P')) return 1;
    if (len == 2 && (k_strncasecmp(t, "br", 2) == 0 || k_strncasecmp(t, "hr", 2) == 0 ||
                     k_strncasecmp(t, "li", 2) == 0 || k_strncasecmp(t, "tr", 2) == 0 ||
                     k_strncasecmp(t, "dt", 2) == 0 || k_strncasecmp(t, "dd", 2) == 0)) return 1;
    if (len == 3 && k_strncasecmp(t, "div", 3) == 0) return 1;
    if (len == 2 && (t[0] == 'h' || t[0] == 'H') && t[1] >= '1' && t[1] <= '6') return 2;
    if (len == 5 && k_strncasecmp(t, "title", 5) == 0) return 2;            /* FB2 section title */
    if (len == 10 && k_strncasecmp(t, "blockquote", 10) == 0) return 1;
    if (len == 7 && k_strncasecmp(t, "section", 7) == 0) return 1;
    return 0;
}

uint32_t epub_html_to_utf8(const uint8_t *raw, uint32_t raw_len, char *dst, uint32_t cap) {
    const char *p = (const char *)raw;
    const char *end = p + raw_len;
    if (raw_len >= 3 && (uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBB && (uint8_t)p[2] == 0xBF) p += 3;
    const char *body = k_stristr(p, "<body");
    if (body) {
        while (body < end && *body != '>') body++;
        if (body < end) p = body + 1;
    }

    uint32_t out = 0;
    int skip_depth = 0, in_heading = 0, need_space = 0, at_line_start = 1;

    while (p < end && out + 80 < cap) {
        if (*p == '<') {
            if (p + 3 < end && p[1] == '!' && p[2] == '-' && p[3] == '-') {
                const char *ce = k_stristr(p + 4, "-->");
                p = ce ? (ce + 3) : end;
                continue;
            }
            const char *tstart = p + 1;
            const char *gt = tstart;
            while (gt < end && *gt != '>') gt++;
            if (gt >= end) break;
            int closing = 0;
            if (tstart < gt && *tstart == '/') { closing = 1; tstart++; }
            const char *tname = tstart;
            while (tstart < gt && *tstart != ' ' && *tstart != '\t' && *tstart != '\r' && *tstart != '\n' && *tstart != '/') tstart++;
            size_t tlen = (size_t)(tstart - tname);

            if ((tlen == 4 && k_strncasecmp(tname, "head", 4) == 0) ||
                (tlen == 5 && k_strncasecmp(tname, "style", 5) == 0) ||
                (tlen == 6 && k_strncasecmp(tname, "script", 6) == 0) ||
                (tlen == 6 && k_strncasecmp(tname, "binary", 6) == 0)) {
                skip_depth += closing ? -1 : 1;
                if (skip_depth < 0) skip_depth = 0;
            } else if (skip_depth == 0) {
                int bt = is_block_tag(tname, tlen);
                if (bt > 0) {
                    if (bt == 2) in_heading = closing ? 0 : 1;
                    if (!at_line_start) { dst[out++] = '\n'; at_line_start = 1; need_space = 0; }
                    if (!closing && bt == 2) dst[out++] = '\x01';
                } else if (!closing && ((tlen == 3 && k_strncasecmp(tname, "img", 3) == 0) ||
                                        (tlen == 5 && k_strncasecmp(tname, "image", 5) == 0))) {
                    char alt[48];
                    alt[0] = 0;
                    xml_get_attr(tname, gt, "alt", alt, sizeof(alt));
                    if (!at_line_start) dst[out++] = '\n';
                    const char *ph = alt[0] ? alt : "\xD7\xAA\xD7\x9E\xD7\x95\xD7\xA0\xD7\x94";
                    dst[out++] = '[';
                    for (const char *s = ph; *s && out + 4 < cap; s++) dst[out++] = *s;
                    dst[out++] = ']';
                    dst[out++] = '\n';
                    at_line_start = 1; need_space = 0;
                } else if (tlen == 2 && (k_strncasecmp(tname, "td", 2) == 0 || k_strncasecmp(tname, "th", 2) == 0)) {
                    if (!at_line_start) need_space = 1;
                }
            }
            p = gt + 1;
            continue;
        }
        if (skip_depth > 0) { p++; continue; }

        char c = *p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { if (!at_line_start) need_space = 1; p++; continue; }
        if (c == '&') {
            p++;
            char ebuf[8];
            int el = decode_entity(&p, end, ebuf);
            if (el > 0) {
                if (el == 1 && ebuf[0] == ' ') { if (!at_line_start) need_space = 1; }
                else {
                    if (need_space && !at_line_start) { dst[out++] = ' '; need_space = 0; }
                    if (at_line_start && in_heading && (out == 0 || dst[out - 1] == '\n')) dst[out++] = '\x01';
                    for (int k = 0; k < el; k++) dst[out++] = ebuf[k];
                    at_line_start = 0;
                }
            }
            continue;
        }
        if (need_space && !at_line_start) { dst[out++] = ' '; need_space = 0; }
        if (at_line_start && in_heading && (out == 0 || dst[out - 1] == '\n')) dst[out++] = '\x01';
        dst[out++] = c;
        at_line_start = 0;
        p++;
    }
    while (out > 0 && (dst[out - 1] == '\n' || dst[out - 1] == ' ' || dst[out - 1] == '\x01')) out--;
    if (out == 0) {
        const char *msg = "\xE2\x80\x94";
        for (const char *s = msg; *s; s++) dst[out++] = *s;
    }
    dst[out] = 0;
    return out;
}

int epub_load_chapter(epub_book_t *book, uint16_t chapter_idx) {
    if (chapter_idx >= book->chapter_count) return EPUB_ERR_CHAPTER;
    if (book->pdf) return pdf_load_page(book, chapter_idx);
    if (book->doc_ctx) return doc_load_chapter(book, chapter_idx);
    if (book->clean_utf8) { os_free(book->clean_utf8); book->clean_utf8 = NULL; }
    book->clean_len = 0;
    book->line_count = 0;
    book->truncated = 0;

    epub_chapter_t *ch = &book->chapters[chapter_idx];
    zip_loc_t loc = { ch->local_off, ch->comp_size, ch->uncomp_size, ch->method };
    uint32_t raw_len = 0;
    uint8_t trunc = 0;
    uint8_t *raw = zip_extract(book->file_handle, book->file_size, &loc, EPUB_MAX_CHAPTER_SZ, &raw_len, &trunc);
    if (!raw) return EPUB_ERR_CHAPTER;
    book->truncated = trunc;

    uint32_t cap = raw_len + raw_len / 4 + 128;
    char *dst = (char *)os_alloc(cap);
    if (!dst) { os_free(raw); return EPUB_ERR_NO_MEM; }

    uint32_t out = epub_html_to_utf8(raw, raw_len, dst, cap);
    os_free(raw);
    book->clean_utf8 = dst;
    book->clean_len = out;
    book->cur_chapter = chapter_idx;
    return EPUB_OK;
}

/* UTF-8 bytes consumed by `wchars` UTF-16 units produced by k_utf8_to_wstr (same nikud rule) */
static uint32_t utf8_bytes_for_wchars(const char *src, uint32_t max_bytes, uint16_t wchars, int strip_nikud) {
    uint32_t i = 0;
    uint16_t wc = 0;
    while (i < max_bytes && wc < wchars) {
        uint8_t c = (uint8_t)src[i];
        uint32_t cp, step;
        if (c < 0x80) { cp = c; step = 1; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < max_bytes) { cp = ((uint32_t)(c & 0x1F) << 6) | ((uint8_t)src[i + 1] & 0x3F); step = 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < max_bytes) { cp = ((uint32_t)(c & 0x0F) << 12) | (((uint8_t)src[i + 1] & 0x3F) << 6) | ((uint8_t)src[i + 2] & 0x3F); step = 3; }
        else if ((c & 0xF8) == 0xF0 && i + 3 < max_bytes) { cp = 0x20; step = 4; }
        else { cp = '?'; step = 1; }
        i += step;
        if (strip_nikud && cp >= 0x0591 && cp <= 0x05C7 && cp != 0x05BE && cp != 0x05C0 && cp != 0x05C3 && cp != 0x05C6) continue;
        wc++;
    }
    while (strip_nikud && i + 1 < max_bytes) {
        uint8_t c = (uint8_t)src[i];
        if ((c & 0xE0) == 0xC0) {
            uint32_t cp = ((uint32_t)(c & 0x1F) << 6) | ((uint8_t)src[i + 1] & 0x3F);
            if (cp >= 0x0591 && cp <= 0x05C7 && cp != 0x05BE && cp != 0x05C0 && cp != 0x05C3 && cp != 0x05C6) { i += 2; continue; }
        }
        break;
    }
    return i;
}

static int ensure_lines(epub_book_t *book, uint32_t need) {
    if (need <= book->max_lines) return 0;
    uint32_t ncap = book->max_lines ? book->max_lines * 2 : 512;
    while (ncap < need) ncap *= 2;
    if (ncap > EPUB_MAX_LINES) ncap = EPUB_MAX_LINES;
    if (need > ncap) return -1;
    epub_line_t *nl = (epub_line_t *)os_alloc(ncap * sizeof(epub_line_t));
    if (!nl) return -1;
    if (book->lines) {
        k_memcpy(nl, book->lines, book->line_count * sizeof(epub_line_t));
        os_free(book->lines);
    }
    book->lines = nl;
    book->max_lines = ncap;
    return 0;
}

/* wbuf (256 wchar) is supplied by the caller from the heap to keep stack usage small */
int epub_paginate_buf(epub_book_t *book, uint32_t font_px, uint32_t max_px, int strip_nikud, uint16_t *wbuf,
                      epub_fit_fn fit, void *fit_ctx) {
    book->line_count = 0;
    if (!book->clean_utf8) return 0;
    if (ensure_lines(book, book->clean_len / 24 + 64) != 0 && ensure_lines(book, 256) != 0) return EPUB_ERR_NO_MEM;

    GUISTR_STYLE_T style;
    k_memset(&style, 0, sizeof(style));
    FN_GUISTR_STYLE_Init(&style, ALIGN_RIGHT_VMID, font_px, 0x0000);

    const char *src = book->clean_utf8;
    uint32_t len = book->clean_len, pos = 0;
    while (pos < len) {
        if (book->line_count >= book->max_lines && ensure_lines(book, book->line_count + 1) != 0) break;
        uint8_t is_head = 0;
        if (src[pos] == '\x01') { is_head = 1; pos++; }
        uint32_t pend = pos;
        while (pend < len && src[pend] != '\n') pend++;
        if (pend == pos) {
            epub_line_t *ln = &book->lines[book->line_count++];
            ln->text_off = pos; ln->byte_len = 0; ln->is_heading = 0; ln->flags = 0;
            pos = pend + 1;
            continue;
        }
        uint32_t pcur = pos;
        while (pcur < pend) {
            if (book->line_count >= book->max_lines && ensure_lines(book, book->line_count + 1) != 0) { pos = len; break; }
            uint32_t slice = pend - pcur;
            if (slice > 480) slice = 480;
            /* only measure what can possibly fit on one line (<= ~70 glyphs at 12px on 240px);
               with vowels shown each letter may carry 2-3 marks, so allow more code units */
            uint16_t wcap = strip_nikud ? 96 : 200;
            uint16_t wlen = (uint16_t)k_utf8_to_wstr(wbuf, wcap + 1u, src + pcur, slice, strip_nikud);
            if (wlen == 0) { pcur = pend; break; }
            uint16_t chars_fit = fit ? fit(fit_ctx, wbuf, wlen, max_px) : 0, px_w = 0;
            uint8_t lflags = 0;
            if (chars_fit == 0) {
                lflags = LINE_SYSFONT;
                FN_GUISTR_LineBreak(&style, wbuf, wlen, GUISTR_STATE_STD, max_px, &chars_fit, &px_w, GUISTR_STATE_WORDBREAK);
            }
            if (chars_fit == 0 || chars_fit > wlen) chars_fit = (wlen > 12) ? 12 : wlen;
            uint32_t bfit = utf8_bytes_for_wchars(src + pcur, slice, chars_fit, strip_nikud);
            if (bfit == 0) bfit = 1;
            epub_line_t *ln = &book->lines[book->line_count++];
            ln->text_off = pcur;
            ln->byte_len = (uint16_t)bfit;
            ln->is_heading = is_head;
            ln->flags = lflags;
            pcur += bfit;
            while (pcur < pend && src[pcur] == ' ') pcur++;
        }
        if (pos < len) pos = (pend < len) ? (pend + 1) : len;
    }
    return 0;
}

uint32_t epub_line_for_offset(const epub_book_t *book, uint32_t byte_off) {
    if (!book || book->line_count == 0) return 0;
    /* binary search: last line whose text_off <= byte_off */
    uint32_t lo = 0, hi = book->line_count;
    while (hi - lo > 1) {
        uint32_t mid = (lo + hi) / 2;
        if (book->lines[mid].text_off <= byte_off) lo = mid; else hi = mid;
    }
    return lo;
}

/* Hebrew vowel points / cantillation (U+0591..U+05C7, except the letter-like maqaf, paseq,
   sof pasuq and nun hafukha) are 2-byte UTF-8 sequences D6 91..D7 87 */
static int nikud_at(const char *s) {
    uint8_t a = (uint8_t)s[0], b = (uint8_t)s[1];
    uint32_t cp;
    if (a == 0xD6 && b >= 0x80 && b <= 0xBF) cp = 0x0580u + (b - 0x80u);
    else if (a == 0xD7 && b >= 0x80 && b <= 0x87) cp = 0x05C0u + (b - 0x80u);
    else return 0;
    return cp >= 0x0591 && cp <= 0x05C7 && cp != 0x05BE && cp != 0x05C0 && cp != 0x05C3 && cp != 0x05C6;
}

static char fold(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

/* case-insensitive (ASCII) search that skips vowel points in both strings, so an
   unvowelled word typed on the keypad finds the same word in a vowelled text */
static const char *find_text(const char *hay, const char *end, const char *needle) {
    for (const char *h = hay; h < end; h++) {
        if (nikud_at(h)) continue;
        const char *p = h, *q = needle;
        while (*q && p < end) {
            if (nikud_at(q)) { q += 2; continue; }
            if (p + 1 < end && nikud_at(p)) { p += 2; continue; }
            if (fold(*p) != fold(*q)) break;
            p++; q++;
        }
        while (*q && nikud_at(q)) q += 2;
        if (!*q) return h;
    }
    return NULL;
}

/* Searches forward from (start_ch, start_off), wrapping once.  Returns 1 if found.
   May load other chapters: the caller must re-paginate whenever book->cur_chapter
   changed or book->line_count became 0. */
int epub_search(epub_book_t *book, const char *needle_utf8, uint16_t start_ch, uint32_t start_off,
                uint16_t *out_ch, uint32_t *out_off) {
    if (!book || !needle_utf8 || !needle_utf8[0] || book->chapter_count == 0) return 0;
    uint16_t orig_ch = book->cur_chapter;
    for (uint16_t pass = 0; pass <= book->chapter_count; pass++) {
        uint16_t ch = (uint16_t)((start_ch + pass) % book->chapter_count);
        if (ch != book->cur_chapter || !book->clean_utf8) {
            if (epub_load_chapter(book, ch) != EPUB_OK) continue;
        }
        if (book->clean_utf8 && book->clean_len > 0) {
            /* pass 0: after the current position; last pass: the part of the start chapter before it */
            uint32_t off0 = (pass == 0 && start_off < book->clean_len) ? start_off : 0u;
            uint32_t lim = (pass == book->chapter_count && start_off < book->clean_len) ? start_off + 64u : book->clean_len;
            if (lim > book->clean_len) lim = book->clean_len;
            if (pass == 0 && start_off >= book->clean_len) continue;
            const char *hit = find_text(book->clean_utf8 + off0, book->clean_utf8 + lim, needle_utf8);
            if (hit) {
                *out_ch = ch;
                *out_off = (uint32_t)(hit - book->clean_utf8);
                return 1;
            }
        }
    }
    if (book->cur_chapter != orig_ch || !book->clean_utf8) epub_load_chapter(book, orig_ch);
    return 0;
}
