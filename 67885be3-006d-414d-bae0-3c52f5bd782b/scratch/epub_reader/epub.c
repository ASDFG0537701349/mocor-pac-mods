#include "epub.h"
#include "inflate.h"
#include "util.h"

#define ERR_BAD_FILE      -1
#define ERR_NO_MEM        -2
#define ERR_UNSUPPORTED   -3
#define ERR_TOO_LARGE     -4

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int sfs_read_at(SFS_HANDLE h, uint32_t off, void *buf, uint32_t len) {
    uint32_t got = 0;
    FN_SFS_SetFilePointer(h, (int64_t)off, SFS_SEEK_BEGIN);
    if (FN_SFS_ReadFile(h, buf, len, &got, NULL) != 0) return -1;
    return (got == len) ? 0 : -1;
}

typedef struct {
    uint32_t local_off;
    uint32_t comp_size;
    uint32_t uncomp_size;
    uint16_t method;
} zip_loc_t;

/* Normalize a ZIP path: resolve '..' and '.' and convert '\' to '/' */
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
        if (cl < sizeof(combined)) {
            k_strlcpy(combined + cl, rel, sizeof(combined) - cl);
        }
    }

    /* Strip #fragment and ?query */
    for (size_t i = 0; combined[i]; i++) {
        if (combined[i] == '#' || combined[i] == '?') { combined[i] = 0; break; }
        if (combined[i] == '\\') combined[i] = '/';
    }

    /* Resolve segments */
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
        if (k_strcmp(start, "..") == 0) {
            if (nseg > 0) nseg--;
        } else if (nseg < 24) {
            segs[nseg++] = start;
        }
    }
    size_t pos = 0;
    for (int i = 0; i < nseg; i++) {
        if (i > 0 && pos + 1 < cap) out[pos++] = '/';
        size_t sl = k_strlen(segs[i]);
        for (size_t j = 0; j < sl && pos + 1 < cap; j++) {
            out[pos++] = segs[i][j];
        }
    }
    out[pos] = 0;
}

/* Simple URL %XX decode in-place */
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
            if (h >= 0 && l >= 0) {
                *w++ = (char)((h << 4) | l);
                r += 3;
                continue;
            }
        }
        *w++ = *r++;
    }
    *w = 0;
}

static int zip_find_entry(const uint8_t *cd, uint32_t cd_size, const char *target, zip_loc_t *out) {
    uint32_t pos = 0;
    size_t tlen = k_strlen(target);
    while (pos + 46 <= cd_size) {
        if (rd32(cd + pos) != 0x02014B50u) break;
        uint16_t method   = rd16(cd + pos + 10);
        uint32_t comp_sz  = rd32(cd + pos + 20);
        uint32_t uncomp_sz= rd32(cd + pos + 24);
        uint16_t fn_len   = rd16(cd + pos + 28);
        uint16_t ex_len   = rd16(cd + pos + 30);
        uint16_t cm_len   = rd16(cd + pos + 32);
        uint32_t loc_off  = rd32(cd + pos + 42);
        if (pos + 46 + fn_len > cd_size) break;
        const char *fn = (const char *)(cd + pos + 46);
        if (fn_len == tlen && k_strncasecmp(fn, target, fn_len) == 0) {
            out->local_off   = loc_off;
            out->comp_size   = comp_sz;
            out->uncomp_size = uncomp_sz;
            out->method      = method;
            return 0;
        }
        pos += 46 + fn_len + ex_len + cm_len;
    }
    return -1;
}

static uint8_t *zip_extract(SFS_HANDLE h, const zip_loc_t *loc, uint32_t max_out, uint32_t *out_len) {
    uint8_t lhdr[30];
    if (sfs_read_at(h, loc->local_off, lhdr, 30) != 0) return NULL;
    if (rd32(lhdr) != 0x04034B50u) return NULL;
    uint16_t fn_len = rd16(lhdr + 26);
    uint16_t ex_len = rd16(lhdr + 28);
    uint32_t data_off = loc->local_off + 30 + fn_len + ex_len;

    uint32_t out_cap = loc->uncomp_size;
    if (out_cap == 0 || out_cap > max_out) out_cap = max_out;

    if (loc->method == 0) {
        uint32_t rlen = (loc->comp_size < out_cap) ? loc->comp_size : out_cap;
        uint8_t *out = (uint8_t *)os_alloc(rlen + 1);
        if (!out) return NULL;
        if (sfs_read_at(h, data_off, out, rlen) != 0) { os_free(out); return NULL; }
        out[rlen] = 0;
        if (out_len) *out_len = rlen;
        return out;
    } else if (loc->method == 8) {
        if (loc->comp_size > max_out + 16384) return NULL;
        uint8_t *comp = (uint8_t *)os_alloc(loc->comp_size + 4);
        if (!comp) return NULL;
        if (sfs_read_at(h, data_off, comp, loc->comp_size) != 0) { os_free(comp); return NULL; }
        uint8_t *out = (uint8_t *)os_alloc(out_cap + 1);
        if (!out) { os_free(comp); return NULL; }
        uint32_t got = 0;
        int rc = raw_inflate(comp, loc->comp_size, out, out_cap, &got);
        os_free(comp);
        if (rc != 0 && got == 0) { os_free(out); return NULL; }
        out[got] = 0;
        if (out_len) *out_len = got;
        return out;
    }
    return NULL;
}

/* Extract attribute value from an XML tag span [tag_start..tag_end] */
static int xml_get_attr(const char *tag, const char *tag_end, const char *attr, char *out, size_t cap) {
    size_t alen = k_strlen(attr);
    const char *p = tag;
    while (p < tag_end) {
        if ((size_t)(tag_end - p) > alen + 2 && k_strncasecmp(p, attr, alen) == 0) {
            const char *q = p + alen;
            while (q < tag_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
            if (q < tag_end && *q == '=') {
                q++;
                while (q < tag_end && (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n')) q++;
                if (q < tag_end && (*q == '"' || *q == '\'')) {
                    char quote = *q++;
                    size_t i = 0;
                    while (q < tag_end && *q != quote) {
                        if (i + 1 < cap) out[i++] = *q;
                        q++;
                    }
                    out[i] = 0;
                    return 0;
                }
            }
        }
        p++;
    }
    return -1;
}

typedef struct {
    char id[48];
    char href[128];
} opf_item_t;

static void parse_opf(epub_book_t *book, const uint8_t *cd, uint32_t cd_size, const char *opf_path, const char *opf_xml, uint32_t opf_len) {
    /* Base directory of OPF */
    char base_dir[128];
    k_strlcpy(base_dir, opf_path, sizeof(base_dir));
    char *last_slash = NULL;
    for (char *s = base_dir; *s; s++) {
        if (*s == '/') last_slash = s;
    }
    if (last_slash) *(last_slash + 1) = 0;
    else base_dir[0] = 0;

    /* Extract <dc:title> or <title> */
    const char *t1 = k_stristr(opf_xml, "dc:title");
    if (t1) {
        const char *gt = t1;
        while (*gt && *gt != '>') gt++;
        if (*gt == '>') {
            gt++;
            const char *end = k_stristr(gt, "</");
            if (end && end > gt) {
                size_t l = (size_t)(end - gt);
                if (l >= sizeof(book->book_title)) l = sizeof(book->book_title) - 1;
                k_memcpy(book->book_title, gt, l);
                book->book_title[l] = 0;
            }
        }
    }

    /* Collect manifest items (up to 256) */
    uint32_t max_items = 256;
    opf_item_t *items = (opf_item_t *)os_alloc(max_items * sizeof(opf_item_t));
    uint32_t nitems = 0;
    char ncx_href[128];
    ncx_href[0] = 0;

    if (items) {
        const char *p = opf_xml;
        const char *end = opf_xml + opf_len;
        while (p < end) {
            const char *lt = NULL;
            for (const char *s = p; s < end; s++) {
                if (*s == '<') { lt = s; break; }
            }
            if (!lt) break;
            const char *gt = NULL;
            for (const char *s = lt + 1; s < end; s++) {
                if (*s == '>') { gt = s; break; }
            }
            if (!gt) break;

            if (lt + 5 < gt && (k_strncasecmp(lt + 1, "item ", 5) == 0 || k_strncasecmp(lt + 1, "opf:item ", 9) == 0)) {
                char id[48], href[128], mtype[64];
                id[0] = href[0] = mtype[0] = 0;
                xml_get_attr(lt, gt, "id", id, sizeof(id));
                xml_get_attr(lt, gt, "href", href, sizeof(href));
                xml_get_attr(lt, gt, "media-type", mtype, sizeof(mtype));
                url_decode(href);
                if (k_stristr(mtype, "ncx") || k_ends_with_ci(href, ".ncx")) {
                    norm_zip_path(base_dir, href, ncx_href, sizeof(ncx_href));
                }
                if (id[0] && href[0] && nitems < max_items) {
                    k_strlcpy(items[nitems].id, id, sizeof(items[nitems].id));
                    norm_zip_path(base_dir, href, items[nitems].href, sizeof(items[nitems].href));
                    nitems++;
                }
            } else if (lt + 8 < gt && (k_strncasecmp(lt + 1, "itemref ", 8) == 0 || k_strncasecmp(lt + 1, "opf:itemref ", 12) == 0)) {
                char idref[48];
                idref[0] = 0;
                if (xml_get_attr(lt, gt, "idref", idref, sizeof(idref)) == 0 && idref[0]) {
                    for (uint32_t j = 0; j < nitems; j++) {
                        if (k_strcmp(items[j].id, idref) == 0) {
                            if (book->chapter_count < EPUB_MAX_CHAPTERS) {
                                epub_chapter_t *ch = &book->chapters[book->chapter_count];
                                k_memset(ch, 0, sizeof(*ch));
                                k_strlcpy(ch->href, items[j].href, sizeof(ch->href));
                                zip_loc_t loc;
                                if (zip_find_entry(cd, cd_size, ch->href, &loc) == 0) {
                                    ch->local_off   = loc.local_off;
                                    ch->comp_size   = loc.comp_size;
                                    ch->uncomp_size = loc.uncomp_size;
                                    ch->method      = loc.method;
                                    book->chapter_count++;
                                }
                            }
                            break;
                        }
                    }
                }
            }
            p = gt + 1;
        }
        os_free(items);
    }

    /* Parse NCX titles if available */
    if (ncx_href[0] && book->chapter_count > 0) {
        zip_loc_t nloc;
        if (zip_find_entry(cd, cd_size, ncx_href, &nloc) == 0) {
            uint32_t nlen = 0;
            uint8_t *ncx = zip_extract(book->file_handle, &nloc, 128 * 1024, &nlen);
            if (ncx) {
                char ncx_dir[128];
                k_strlcpy(ncx_dir, ncx_href, sizeof(ncx_dir));
                char *ls = NULL;
                for (char *s = ncx_dir; *s; s++) if (*s == '/') ls = s;
                if (ls) *(ls + 1) = 0; else ncx_dir[0] = 0;

                const char *np = (const char *)ncx;
                const char *ne = np + nlen;
                char cur_label[64];
                cur_label[0] = 0;
                while (np < ne) {
                    const char *pt = k_stristr(np, "<navPoint");
                    if (!pt || pt >= ne) break;
                    const char *nxt = k_stristr(pt + 9, "<navPoint");
                    const char *lim = (nxt && nxt < ne) ? nxt : ne;

                    /* Find <text>...</text> */
                    cur_label[0] = 0;
                    const char *tx = k_stristr(pt, "<text");
                    if (tx && tx < lim) {
                        while (tx < lim && *tx != '>') tx++;
                        if (tx < lim && *tx == '>') {
                            tx++;
                            const char *txe = k_stristr(tx, "</text");
                            if (txe && txe < lim) {
                                size_t l = (size_t)(txe - tx);
                                if (l >= sizeof(cur_label)) l = sizeof(cur_label) - 1;
                                k_memcpy(cur_label, tx, l);
                                cur_label[l] = 0;
                            }
                        }
                    }

                    /* Find <content src="..."/> */
                    const char *ct = k_stristr(pt, "<content");
                    if (ct && ct < lim && cur_label[0]) {
                        const char *cte = ct;
                        while (cte < lim && *cte != '>') cte++;
                        char src[128], full[128];
                        src[0] = 0;
                        if (xml_get_attr(ct, cte, "src", src, sizeof(src)) == 0 && src[0]) {
                            url_decode(src);
                            norm_zip_path(ncx_dir, src, full, sizeof(full));
                            for (uint16_t ci = 0; ci < book->chapter_count; ci++) {
                                if (k_stricmp(book->chapters[ci].href, full) == 0 && book->chapters[ci].title[0] == 0) {
                                    k_strlcpy(book->chapters[ci].title, cur_label, sizeof(book->chapters[ci].title));
                                }
                            }
                        }
                    }
                    np = pt + 9;
                }
                os_free(ncx);
            }
        }
    }
}

int epub_open(epub_book_t *book, const uint16_t *wpath) {
    k_memset(book, 0, sizeof(*book));
    k_wstrcpy(book->wpath, wpath, 260);

    book->chapters = (epub_chapter_t *)os_alloc(EPUB_MAX_CHAPTERS * sizeof(epub_chapter_t));
    if (!book->chapters) return ERR_NO_MEM;
    k_memset(book->chapters, 0, EPUB_MAX_CHAPTERS * sizeof(epub_chapter_t));

    SFS_HANDLE h = FN_SFS_CreateFile(wpath, SFS_MODE_READ_EXIST, 0, 0);
    if (!h) { os_free(book->chapters); book->chapters = NULL; return ERR_BAD_FILE; }
    book->file_handle = h;

    uint32_t fsize = 0;
    if (FN_SFS_GetFileSize(h, &fsize) != 0 || fsize < 22) {
        epub_close(book);
        return ERR_BAD_FILE;
    }

    /* Search EOCD in last up to 16 KB */
    uint32_t tail_sz = (fsize > 16384) ? 16384 : fsize;
    uint32_t tail_off = fsize - tail_sz;
    uint8_t *tail = (uint8_t *)os_alloc(tail_sz);
    if (!tail) { epub_close(book); return ERR_NO_MEM; }
    if (sfs_read_at(h, tail_off, tail, tail_sz) != 0) {
        os_free(tail); epub_close(book); return ERR_BAD_FILE;
    }

    int32_t eocd = -1;
    for (int32_t i = (int32_t)tail_sz - 22; i >= 0; i--) {
        if (tail[i] == 0x50 && tail[i+1] == 0x4B && tail[i+2] == 0x05 && tail[i+3] == 0x06) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0) { os_free(tail); epub_close(book); return ERR_BAD_FILE; }

    uint32_t cd_size = rd32(tail + eocd + 12);
    uint32_t cd_off  = rd32(tail + eocd + 16);
    os_free(tail);

    if (cd_size == 0 || cd_size > 512 * 1024 || cd_off + cd_size > fsize) {
        epub_close(book);
        return ERR_BAD_FILE;
    }

    uint8_t *cd = (uint8_t *)os_alloc(cd_size);
    if (!cd) { epub_close(book); return ERR_NO_MEM; }
    if (sfs_read_at(h, cd_off, cd, cd_size) != 0) {
        os_free(cd); epub_close(book); return ERR_BAD_FILE;
    }

    /* Find META-INF/container.xml */
    char opf_path[128];
    opf_path[0] = 0;
    zip_loc_t cloc;
    if (zip_find_entry(cd, cd_size, "META-INF/container.xml", &cloc) == 0) {
        uint32_t clen = 0;
        uint8_t *cxml = zip_extract(h, &cloc, 32768, &clen);
        if (cxml) {
            const char *rf = k_stristr((const char *)cxml, "full-path");
            if (rf) {
                xml_get_attr(rf, (const char *)cxml + clen, "full-path", opf_path, sizeof(opf_path));
                url_decode(opf_path);
            }
            os_free(cxml);
        }
    }

    if (opf_path[0]) {
        zip_loc_t oloc;
        if (zip_find_entry(cd, cd_size, opf_path, &oloc) == 0) {
            uint32_t olen = 0;
            uint8_t *oxml = zip_extract(h, &oloc, 256 * 1024, &olen);
            if (oxml) {
                parse_opf(book, cd, cd_size, opf_path, (const char *)oxml, olen);
                os_free(oxml);
            }
        }
    }

    /* Fallback if no spine found: scan CD for .xhtml / .html / .htm */
    if (book->chapter_count == 0) {
        uint32_t pos = 0;
        while (pos + 46 <= cd_size && book->chapter_count < EPUB_MAX_CHAPTERS) {
            if (rd32(cd + pos) != 0x02014B50u) break;
            uint16_t method   = rd16(cd + pos + 10);
            uint32_t comp_sz  = rd32(cd + pos + 20);
            uint32_t uncomp_sz= rd32(cd + pos + 24);
            uint16_t fn_len   = rd16(cd + pos + 28);
            uint16_t ex_len   = rd16(cd + pos + 30);
            uint16_t cm_len   = rd16(cd + pos + 32);
            uint32_t loc_off  = rd32(cd + pos + 42);
            if (pos + 46 + fn_len > cd_size) break;
            if (fn_len > 4 && fn_len < 127) {
                char fn[128];
                k_memcpy(fn, cd + pos + 46, fn_len);
                fn[fn_len] = 0;
                if (k_ends_with_ci(fn, ".xhtml") || k_ends_with_ci(fn, ".html") || k_ends_with_ci(fn, ".htm")) {
                    epub_chapter_t *ch = &book->chapters[book->chapter_count++];
                    k_memset(ch, 0, sizeof(*ch));
                    k_strlcpy(ch->href, fn, sizeof(ch->href));
                    ch->local_off = loc_off;
                    ch->comp_size = comp_sz;
                    ch->uncomp_size = uncomp_sz;
                    ch->method = method;
                }
            }
            pos += 46 + fn_len + ex_len + cm_len;
        }
    }

    os_free(cd);

    if (book->chapter_count == 0) {
        epub_close(book);
        return ERR_BAD_FILE;
    }

    /* Fill fallback book title from filename if missing */
    if (book->book_title[0] == 0) {
        const uint16_t *last_sep = wpath;
        for (const uint16_t *s = wpath; *s; s++) {
            if (*s == '\\' || *s == '/') last_sep = s + 1;
        }
        k_wstr_to_utf8(book->book_title, sizeof(book->book_title), last_sep);
        size_t tl = k_strlen(book->book_title);
        if (tl > 5 && k_ends_with_ci(book->book_title, ".epub")) {
            book->book_title[tl - 5] = 0;
        }
    }

    book->lines = (epub_line_t *)os_alloc(EPUB_MAX_LINES * sizeof(epub_line_t));
    if (!book->lines) { epub_close(book); return ERR_NO_MEM; }
    book->max_lines = EPUB_MAX_LINES;

    return 0;
}

void epub_close(epub_book_t *book) {
    if (book->clean_utf8) { os_free(book->clean_utf8); book->clean_utf8 = NULL; }
    if (book->lines)      { os_free(book->lines);      book->lines = NULL; }
    if (book->chapters)   { os_free(book->chapters);   book->chapters = NULL; }
    if (book->file_handle){ FN_SFS_CloseFile(book->file_handle); book->file_handle = 0; }
    book->chapter_count = 0;
    book->line_count = 0;
    book->clean_len = 0;
}

/* Decode HTML entity starting after '&', returns UTF-8 length written to out, advances *src */
static int decode_entity(const char **src, const char *end, char *out) {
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
            for (size_t i = 2; i < len; i++) {
                int v = hex_val(p[i]);
                if (v < 0) { cp = 0; break; }
                cp = (cp << 4) | (uint32_t)v;
            }
        } else {
            for (size_t i = 1; i < len; i++) {
                if (p[i] < '0' || p[i] > '9') { cp = 0; break; }
                cp = cp * 10 + (uint32_t)(p[i] - '0');
            }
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
    else if (len == 5 && k_strncasecmp(p, "ldquo", 5) == 0) cp = '"';
    else if (len == 5 && k_strncasecmp(p, "rdquo", 5) == 0) cp = '"';
    else if (len == 5 && k_strncasecmp(p, "lsquo", 5) == 0) cp = '\'';
    else if (len == 5 && k_strncasecmp(p, "rsquo", 5) == 0) cp = '\'';
    else cp = ' ';

    if (cp == 0) return 0;
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp <= 0xFFFF) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = ' ';
    return 1;
}

static int is_block_tag(const char *t, size_t len) {
    if (len == 1 && (t[0] == 'p' || t[0] == 'P')) return 1;
    if (len == 2 && k_strncasecmp(t, "br", 2) == 0) return 1;
    if (len == 2 && k_strncasecmp(t, "hr", 2) == 0) return 1;
    if (len == 2 && k_strncasecmp(t, "li", 2) == 0) return 1;
    if (len == 2 && k_strncasecmp(t, "tr", 2) == 0) return 1;
    if (len == 3 && k_strncasecmp(t, "div", 3) == 0) return 1;
    if (len == 2 && (t[0] == 'h' || t[0] == 'H') && t[1] >= '1' && t[1] <= '6') return 2;
    if (len == 10 && k_strncasecmp(t, "blockquote", 10) == 0) return 1;
    return 0;
}

int epub_load_chapter(epub_book_t *book, uint16_t chapter_idx) {
    if (chapter_idx >= book->chapter_count) return ERR_BAD_FILE;
    if (book->clean_utf8) { os_free(book->clean_utf8); book->clean_utf8 = NULL; }
    book->clean_len = 0;
    book->line_count = 0;

    epub_chapter_t *ch = &book->chapters[chapter_idx];
    zip_loc_t loc = { ch->local_off, ch->comp_size, ch->uncomp_size, ch->method };
    uint32_t raw_len = 0;
    uint8_t *raw = zip_extract(book->file_handle, &loc, EPUB_MAX_CHAPTER_SZ, &raw_len);
    if (!raw) return ERR_UNSUPPORTED;

    char *dst = (char *)os_alloc(raw_len + 16);
    if (!dst) { os_free(raw); return ERR_NO_MEM; }

    const char *p = (const char *)raw;
    const char *end = p + raw_len;
    /* Skip UTF-8 BOM if present */
    if (raw_len >= 3 && (uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBB && (uint8_t)p[2] == 0xBF) p += 3;

    /* If <body> exists, jump right into it */
    const char *body = k_stristr(p, "<body");
    if (body) {
        while (body < end && *body != '>') body++;
        if (body < end) p = body + 1;
    }

    uint32_t out = 0;
    int skip_depth = 0;
    int in_heading = 0;
    int need_space = 0;
    int at_line_start = 1;

    while (p < end && out + 8 < raw_len + 16) {
        if (*p == '<') {
            /* Comment <!-- ... --> */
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

            if (tlen == 4 && k_strncasecmp(tname, "head", 4) == 0) {
                skip_depth += closing ? -1 : 1;
                if (skip_depth < 0) skip_depth = 0;
            } else if ((tlen == 5 && k_strncasecmp(tname, "style", 5) == 0) ||
                       (tlen == 6 && k_strncasecmp(tname, "script", 6) == 0)) {
                skip_depth += closing ? -1 : 1;
                if (skip_depth < 0) skip_depth = 0;
            } else if (skip_depth == 0) {
                int bt = is_block_tag(tname, tlen);
                if (bt > 0) {
                    if (bt == 2) in_heading = closing ? 0 : 1;
                    if (!at_line_start) {
                        dst[out++] = '\n';
                        at_line_start = 1;
                        need_space = 0;
                    }
                    if (!closing && bt == 2) {
                        dst[out++] = '\x01'; /* Heading marker */
                    }
                }
            }
            p = gt + 1;
            continue;
        }

        if (skip_depth > 0) { p++; continue; }

        char c = *p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (!at_line_start) need_space = 1;
            p++;
            continue;
        }

        if (c == '&') {
            p++;
            char ebuf[8];
            int el = decode_entity(&p, end, ebuf);
            if (el > 0) {
                if (el == 1 && ebuf[0] == ' ') {
                    if (!at_line_start) need_space = 1;
                } else {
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

    os_free(raw);
    dst[out] = 0;
    book->clean_utf8 = dst;
    book->clean_len = out;
    book->cur_chapter = chapter_idx;
    return 0;
}

/* Compute UTF-8 byte length corresponding to `wchars` UTF-16LE code units produced by k_utf8_to_wstr */
static uint32_t utf8_bytes_for_wchars(const char *src, uint32_t max_bytes, uint16_t wchars, int strip_nikud) {
    uint32_t i = 0;
    uint16_t wc = 0;
    while (i < max_bytes && wc < wchars) {
        uint8_t c = (uint8_t)src[i];
        uint32_t cp = 0;
        uint32_t step = 1;
        if (c < 0x80) { cp = c; step = 1; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < max_bytes) {
            cp = ((uint32_t)(c & 0x1F) << 6) | ((uint8_t)src[i + 1] & 0x3F);
            step = 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < max_bytes) {
            cp = ((uint32_t)(c & 0x0F) << 12) | (((uint8_t)src[i + 1] & 0x3F) << 6) | ((uint8_t)src[i + 2] & 0x3F);
            step = 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < max_bytes) {
            cp = 0x20; step = 4;
        } else { cp = '?'; step = 1; }
        i += step;
        if (strip_nikud && cp >= 0x0591 && cp <= 0x05C7 && cp != 0x05BE && cp != 0x05C0 && cp != 0x05C3 && cp != 0x05C6) {
            continue;
        }
        wc++;
    }
    /* Also consume any trailing nikud attached to the last consumed base letter */
    while (strip_nikud && i < max_bytes) {
        uint8_t c = (uint8_t)src[i];
        if ((c & 0xE0) == 0xC0 && i + 1 < max_bytes) {
            uint32_t cp = ((uint32_t)(c & 0x1F) << 6) | ((uint8_t)src[i + 1] & 0x3F);
            if (cp >= 0x0591 && cp <= 0x05C7 && cp != 0x05BE && cp != 0x05C0 && cp != 0x05C3 && cp != 0x05C6) {
                i += 2;
                continue;
            }
        }
        break;
    }
    return i;
}

void epub_paginate(epub_book_t *book, uint32_t font_size, uint32_t max_px, int strip_nikud) {
    book->line_count = 0;
    if (!book->clean_utf8 || !book->lines) return;

    GUISTR_STYLE_T style;
    k_memset(&style, 0, sizeof(style));
    FN_GUISTR_STYLE_Init(&style, ALIGN_RIGHT_VMID, font_size, 0x0000);

    uint16_t wbuf[256];
    const char *src = book->clean_utf8;
    uint32_t len = book->clean_len;
    uint32_t pos = 0;

    while (pos < len && book->line_count < book->max_lines) {
        /* Find end of paragraph ('\n') */
        uint8_t is_head = 0;
        if (src[pos] == '\x01') {
            is_head = 1;
            pos++;
        }
        uint32_t pend = pos;
        while (pend < len && src[pend] != '\n') pend++;

        if (pend == pos) {
            /* Blank line between paragraphs */
            epub_line_t *ln = &book->lines[book->line_count++];
            ln->text_off = pos;
            ln->byte_len = 0;
            ln->is_heading = 0;
            pos = pend + 1;
            continue;
        }

        uint32_t pcur = pos;
        while (pcur < pend && book->line_count < book->max_lines) {
            uint32_t slice = pend - pcur;
            if (slice > 480) slice = 480;
            uint16_t wlen = (uint16_t)k_utf8_to_wstr(wbuf, 255, src + pcur, slice, strip_nikud);
            if (wlen == 0) break;

            uint16_t chars_fit = 0, px_w = 0;
            FN_GUISTR_LineBreak(&style, wbuf, wlen, GUISTR_STATE_STD, max_px, &chars_fit, &px_w, GUISTR_STATE_WORDBREAK);
            if (chars_fit == 0) chars_fit = (wlen > 12) ? 12 : wlen;

            uint32_t bfit = utf8_bytes_for_wchars(src + pcur, slice, chars_fit, strip_nikud);
            if (bfit == 0) bfit = 1;

            epub_line_t *ln = &book->lines[book->line_count++];
            ln->text_off = pcur;
            ln->byte_len = (uint16_t)bfit;
            ln->is_heading = is_head;

            pcur += bfit;
            while (pcur < pend && src[pcur] == ' ') pcur++;
        }

        pos = (pend < len) ? (pend + 1) : len;
    }
}

int epub_find_in_chapter(const epub_book_t *book, const char *utf8_query, uint32_t start_line) {
    if (!book || !book->clean_utf8 || !utf8_query || !utf8_query[0]) return -1;
    for (uint32_t i = start_line; i < book->line_count; i++) {
        uint32_t off = book->lines[i].text_off;
        uint16_t blen = book->lines[i].byte_len;
        if (blen == 0) continue;
        char tmp[512];
        uint32_t copy_len = (blen < sizeof(tmp) - 1) ? blen : (sizeof(tmp) - 1);
        k_memcpy(tmp, book->clean_utf8 + off, copy_len);
        tmp[copy_len] = 0;
        if (k_stristr(tmp, utf8_query)) return (int)i;
    }
    return -1;
}
