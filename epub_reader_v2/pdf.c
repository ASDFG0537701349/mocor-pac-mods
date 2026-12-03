/* PDF text reader for the EPUB Reader app (UMS9117 / MOCOR, 240x320).
 *
 * The PDF is shown as reflowed text, one "chapter" per page, through the same
 * epub_book_t / pagination / bookmarks code as EPUB books.
 *
 *  - objects are located by scanning the file for "N G obj" (robust to broken
 *    or missing xref tables; later definitions win, as with incremental saves)
 *  - compressed object streams (/Type/ObjStm, PDF 1.5+) are indexed at open
 *  - page order from the /Root -> /Pages tree, fallback: /Type/Page in file order
 *  - streams: none or /FlateDecode (the app's inflate); other filters -> page "—"
 *  - text: Tj TJ ' " with Td TD T* Tm line tracking; fonts mapped through
 *    /ToUnicode CMaps (bfchar/bfrange, 1- and 2-byte codes) or /Differences
 *    (uniXXXX, afii57664..afii57690 Hebrew), else Latin-1
 *  - Hebrew stored in visual order (final letters at word starts) is reversed
 *
 * Memory: everything is heap allocated and size-capped; no .data/.bss.
 * All reads of file data are byte reads (SCTLR.A = 1).
 * The code lives in its own cave (section .pdf), see linker.ld.
 */
#include "epub.h"
#include "util.h"
#include "inflate.h"
#include "img_dec.h"

#define PDF_SEC __attribute__((section(".pdf.text")))

#define PDF_MAX_PAGES     EPUB_MAX_CHAPTERS
#define PDF_MAX_OBJ       200000u            /* highest object number accepted */
#define PDF_SCAN_CHUNK    16384u
#define PDF_OBUF          6144u              /* dictionary window */
#define PDF_MAX_COMP      (512u * 1024u)     /* compressed stream cap */
#define PDF_MAX_OBJSTM    512u
#define PDF_MAX_FONTS     12u
#define PDF_MAX_MAPS      3072u              /* CMap ranges per font */
#define PDF_OUT_CAP       EPUB_MAX_CHAPTER_SZ

#define XREF_STM          0x80000000u        /* | stm_index << 12 | idx (in-stream index) */

typedef struct { uint16_t lo, hi, dst, pad; } cmap_t;

typedef struct {
    char     name[16];
    uint8_t  two_byte, has_map;
    uint16_t nmap;
    cmap_t  *map;          /* sorted by lo */
    uint16_t *simple;      /* 256 entries for 1-byte fonts (NULL = Latin-1) */
} font_t;

typedef struct {
    SFS_HANDLE h;
    uint32_t   fsize;
    uint32_t  *xoff;       /* [num]: file offset + 1 (after "obj"), or XREF_STM|... */
    uint32_t   nobj;       /* table size */
    uint32_t  *stm;        /* object numbers of the ObjStm objects */
    uint32_t   nstm;
    uint32_t   root;
    char      *obuf;       /* PDF_OBUF + 1 */
    /* last decompressed ObjStm */
    uint32_t   c_num, c_len, c_first;
    uint8_t   *c_data;
    /* per page */
    font_t     font[PDF_MAX_FONTS];
    uint32_t   nfont;
} pdf_t;

/* ------------------------------------------------------------ helpers */
PDF_SEC static int is_ws(int c)    { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == 0; }
PDF_SEC static int is_delim(int c) { return is_ws(c) || c == '/' || c == '<' || c == '>' || c == '[' || c == ']' || c == '(' || c == ')' || c == '%' || c == '{' || c == '}'; }
PDF_SEC static int is_dig(int c)   { return c >= '0' && c <= '9'; }

PDF_SEC static int read_at(pdf_t *p, uint32_t off, void *buf, uint32_t len, uint32_t *got) {
    *got = 0;
    if (off >= p->fsize) return -1;
    if (len > p->fsize - off) len = p->fsize - off;
    if (FN_SFS_SetFilePointer(p->h, (int64_t)off, SFS_SEEK_BEGIN) != 0) return -1;
    if (FN_SFS_ReadFile(p->h, buf, len, got, NULL) != 0) return -1;
    return 0;
}

PDF_SEC static const char *skip_ws(const char *s, const char *e) {
    while (s < e) {
        if (*s == '%') { while (s < e && *s != '\n' && *s != '\r') s++; continue; }
        if (!is_ws(*s)) break;
        s++;
    }
    return s;
}

PDF_SEC static uint32_t parse_uint(const char **ps, const char *e, int *ok) {
    const char *s = skip_ws(*ps, e);
    uint32_t v = 0; int n = 0;
    while (s < e && is_dig(*s) && n < 10) { v = v * 10u + (uint32_t)(*s - '0'); s++; n++; }
    *ok = n > 0;
    *ps = s;
    return v;
}

/* "N G R" at s -> N, or 0 */
PDF_SEC static uint32_t parse_ref(const char *s, const char *e) {
    int ok1, ok2;
    uint32_t n = parse_uint(&s, e, &ok1);
    (void)parse_uint(&s, e, &ok2);
    s = skip_ws(s, e);
    if (ok1 && ok2 && s < e && *s == 'R' && (s + 1 >= e || is_delim(s[1]))) return n;
    return 0;
}

/* finds /key (exact name) in [d, e); returns pointer just after it */
PDF_SEC static const char *find_key(const char *d, const char *e, const char *key) {
    uint32_t kl = (uint32_t)k_strlen(key);
    for (const char *s = d; s + kl < e; s++) {
        if (*s != '/') continue;
        uint32_t i = 0;
        while (i < kl && s[1 + i] == key[i]) i++;
        if (i == kl && is_delim(s[1 + kl])) return s + 1 + kl;
    }
    return NULL;
}

/* end of the value that starts at s (dict, array, string or token) */
PDF_SEC static const char *value_end(const char *s, const char *e) {
    s = skip_ws(s, e);
    if (s >= e) return e;
    if (*s == '<' && s + 1 < e && s[1] == '<') {
        int depth = 0;
        while (s < e) {
            if (*s == '<' && s + 1 < e && s[1] == '<') { depth++; s += 2; continue; }
            if (*s == '>' && s + 1 < e && s[1] == '>') { depth--; s += 2; if (!depth) return s; continue; }
            if (*s == '(') { int pd = 0; while (s < e) { if (*s == '\\') { s += 2; continue; } if (*s == '(') pd++; if (*s == ')' && --pd == 0) break; s++; } }
            s++;
        }
        return e;
    }
    if (*s == '[') {
        int depth = 0;
        while (s < e) { if (*s == '[') depth++; if (*s == ']' && --depth == 0) return s + 1; s++; }
        return e;
    }
    s++;
    while (s < e && !is_delim(*s)) s++;
    return s;
}

/* ------------------------------------------------------------ inflate */
/* zlib stream -> heap buffer (NUL-terminated); output capped at max_out */
PDF_SEC static uint8_t *flate(const uint8_t *src, uint32_t len, uint32_t max_out, uint32_t *out_len) {
    *out_len = 0;
    if (len < 3) return NULL;
    uint32_t skip = ((src[0] & 0x0F) == 8 && ((src[0] << 8) | src[1]) % 31 == 0) ? 2u : 0u;
    uint32_t cap = len * 6u + 1024u;
    if (cap > max_out || cap < len) cap = max_out;
    for (;;) {
        uint8_t *out = (uint8_t *)os_alloc(cap + 1);
        if (!out) return NULL;
        uint32_t got = 0;
        int rc = raw_inflate(src + skip, len - skip, out, cap, &got);
        if (rc == -2 && cap < max_out) {           /* too small: grow once to the cap */
            os_free(out);
            cap = max_out;
            continue;
        }
        if (got == 0 && rc != 0) { os_free(out); return NULL; }
        out[got] = 0;
        *out_len = got;
        return out;
    }
}

/* ------------------------------------------------------------ objects */
PDF_SEC static uint32_t xget(pdf_t *p, uint32_t num) { return num < p->nobj ? p->xoff[num] : 0; }

PDF_SEC static int xset(pdf_t *p, uint32_t num, uint32_t v) {
    if (num == 0 || num > PDF_MAX_OBJ) return 0;
    if (num >= p->nobj) {
        uint32_t ncap = p->nobj ? p->nobj : 1024u;
        while (ncap <= num) ncap *= 2u;
        uint32_t *n = (uint32_t *)os_alloc(ncap * 4u);
        if (!n) return -1;
        k_memset(n, 0, ncap * 4u);
        if (p->xoff) { k_memcpy(n, p->xoff, p->nobj * 4u); os_free(p->xoff); }
        p->xoff = n; p->nobj = ncap;
    }
    p->xoff[num] = v;
    return 0;
}

PDF_SEC static uint8_t *get_stream_at(pdf_t *p, uint32_t off, uint32_t max_out, uint32_t *out_len, int raw);

PDF_SEC static int load_objstm(pdf_t *p, uint32_t stm_num) {
    if (p->c_data && p->c_num == stm_num) return 0;
    if (p->c_data) { os_free(p->c_data); p->c_data = NULL; }
    uint32_t x = xget(p, stm_num);
    if (!x || (x & XREF_STM)) return -1;
    uint32_t len = 0;
    uint8_t *d = get_stream_at(p, x - 1, 1024u * 1024u, &len, 0);
    if (!d) return -1;
    p->c_data = d; p->c_len = len; p->c_num = stm_num;
    return 0;
}

/* Copies object `num` (text after "obj", up to endobj/stream) into p->obuf.
 * Returns length, 0 if missing. */
PDF_SEC static uint32_t get_obj(pdf_t *p, uint32_t num) {
    p->obuf[0] = 0;
    uint32_t x = xget(p, num);
    if (!x) return 0;
    uint32_t n = 0;
    if (!(x & XREF_STM)) {
        if (read_at(p, x - 1, p->obuf, PDF_OBUF, &n) != 0) return 0;
    } else {
        uint32_t si = (x >> 12) & 0x7FFFFu, idx = x & 0xFFFu;
        if (si >= p->nstm || load_objstm(p, p->stm[si]) != 0) return 0;
        /* header: N pairs "objnum offset", data begins at /First */
        uint32_t sx = xget(p, p->stm[si]);
        uint32_t got = 0;
        if (!sx || read_at(p, sx - 1, p->obuf, 512, &got) != 0) return 0;
        const char *de = p->obuf + got;
        const char *f = find_key(p->obuf, de, "First");
        int ok;
        uint32_t first = f ? parse_uint(&f, de, &ok) : 0;
        const char *s = (const char *)p->c_data, *e = s + p->c_len;
        uint32_t off = 0, next = 0xFFFFFFFFu;
        for (uint32_t i = 0; i <= idx + 1; i++) {
            (void)parse_uint(&s, e, &ok); if (!ok) break;
            uint32_t o = parse_uint(&s, e, &ok); if (!ok) break;
            if (i == idx) off = o; else if (i == idx + 1) next = o;
        }
        if (first + off >= p->c_len) return 0;
        n = p->c_len - first - off;
        if (next != 0xFFFFFFFFu && next > off && next - off < n) n = next - off;
        if (n > PDF_OBUF) n = PDF_OBUF;
        k_memcpy(p->obuf, p->c_data + first + off, n);
    }
    p->obuf[n] = 0;
    for (uint32_t i = 0; i + 6 <= n; i++) {        /* cut at endobj / stream */
        if ((p->obuf[i] == 'e' && k_memcmp(p->obuf + i, "endobj", 6) == 0) ||
            (p->obuf[i] == 's' && k_memcmp(p->obuf + i, "stream", 6) == 0 && (i == 0 || is_ws(p->obuf[i - 1]) || p->obuf[i - 1] == '>'))) {
            n = i; p->obuf[n] = 0; break;
        }
    }
    return n;
}

/* integer value of /key in the dictionary text; follows one indirect ref */
PDF_SEC static int dict_int(pdf_t *p, const char *d, const char *e, const char *key, uint32_t *out) {
    const char *v = find_key(d, e, key);
    if (!v) return 0;
    uint32_t r = parse_ref(v, e);
    int ok;
    if (r) {
        uint32_t n = get_obj(p, r);
        const char *s = p->obuf;
        *out = parse_uint(&s, p->obuf + n, &ok);
        return ok;
    }
    *out = parse_uint(&v, e, &ok);
    return ok;
}

/* stream of the object whose text starts at file offset `off` */
/* keep_raw != 0: the stored bytes, whatever the filter (page images are decoded by img_dec.c) */
PDF_SEC static uint8_t *get_stream_at(pdf_t *p, uint32_t off, uint32_t max_out, uint32_t *out_len, int keep_raw) {
    *out_len = 0;
    char *hd = (char *)os_alloc(1024 + 1);
    if (!hd) return NULL;
    uint32_t got = 0;
    if (read_at(p, off, hd, 1024, &got) != 0 || got < 8) { os_free(hd); return NULL; }
    hd[got] = 0;
    const char *e = hd + got, *st = NULL;
    for (const char *s = hd; s + 6 <= e; s++)
        if (*s == 's' && k_memcmp(s, "stream", 6) == 0 && (s == hd || is_ws(s[-1]) || s[-1] == '>')) { st = s; break; }
    if (!st) { os_free(hd); return NULL; }
    uint32_t data = off + (uint32_t)(st + 6 - hd);
    const char *q = st + 6;
    if (q < e && *q == '\r') { q++; data++; }
    if (q < e && *q == '\n') { data++; }

    int flate_f = 0, other_f = 0;
    const char *fv = find_key(hd, st, "Filter");
    if (fv) {
        const char *fe = value_end(fv, st);
        if (find_key(fv, fe, "FlateDecode") || find_key(fv, fe, "Fl")) flate_f = 1;
        /* any other named filter in the value -> unsupported */
        for (const char *t = fv; t < fe; t++)
            if (*t == '/' && !(k_memcmp(t, "/FlateDecode", 12) == 0 || (k_memcmp(t, "/Fl", 3) == 0 && is_delim(t[3])))) other_f = 1;
    }
    /* copy the dict bounds before dict_int() reuses p->obuf (hd is our own buffer) */
    uint32_t slen = 0;
    int have_len = dict_int(p, hd, st, "Length", &slen);
    os_free(hd);
    if (other_f && !keep_raw) return NULL;
    if (data >= p->fsize) return NULL;
    if (!have_len || slen == 0 || slen > p->fsize - data) slen = p->fsize - data;  /* bad /Length: read to EOF */
    if (slen > (keep_raw ? max_out : PDF_MAX_COMP)) slen = keep_raw ? max_out : PDF_MAX_COMP;

    uint8_t *raw = (uint8_t *)os_alloc(slen + 1);
    if (!raw) return NULL;
    if (read_at(p, data, raw, slen, &got) != 0 || got == 0) { os_free(raw); return NULL; }
    if (!flate_f || keep_raw) {
        if (got > max_out) got = max_out;
        raw[got] = 0;
        *out_len = got;
        return raw;
    }
    uint8_t *out = flate(raw, got, max_out, out_len);
    os_free(raw);
    return out;
}

PDF_SEC static uint8_t *get_stream(pdf_t *p, uint32_t num, uint32_t max_out, uint32_t *out_len) {
    *out_len = 0;
    uint32_t x = xget(p, num);
    if (!x || (x & XREF_STM)) return NULL;          /* streams are never inside ObjStm */
    return get_stream_at(p, x - 1, max_out, out_len, 0);
}

/* ------------------------------------------------------------ open: scan */
PDF_SEC static void scan_file(pdf_t *p) {
    uint8_t *buf = (uint8_t *)os_alloc(PDF_SCAN_CHUNK + 64);
    if (!buf) return;
    uint32_t base = 0, keep = 0;
    while (base < p->fsize) {
        uint32_t got = 0;
        if (read_at(p, base + keep, buf + keep, PDF_SCAN_CHUNK, &got) != 0 || got == 0) break;
        uint32_t n = keep + got;
        int last = (base + n >= p->fsize);
        uint32_t lim = last ? n : n - 48;
        for (uint32_t i = 2; i < lim; i++) {
            if (buf[i] == 'o' && buf[i + 1] == 'b' && buf[i + 2] == 'j' && (i + 3 >= n || is_delim(buf[i + 3]))) {
                /* back: ws gen ws num (ws|start) */
                int32_t j = (int32_t)i - 1;
                if (!is_ws(buf[j])) continue;
                while (j >= 0 && is_ws(buf[j])) j--;
                int32_t ge = j;
                while (j >= 0 && is_dig(buf[j])) j--;
                if (j == ge || j < 0 || !is_ws(buf[j])) continue;
                while (j >= 0 && is_ws(buf[j])) j--;
                int32_t ne = j;
                while (j >= 0 && is_dig(buf[j])) j--;
                if (j == ne || (j >= 0 && !is_ws(buf[j]))) continue;
                if (ne - j > 7) continue;
                uint32_t num = 0;
                for (int32_t k = j + 1; k <= ne; k++) num = num * 10u + (uint32_t)(buf[k] - '0');
                uint32_t off = base + i + 3;
                if (xset(p, num, off + 1) != 0) break;
                /* ObjStm? look at the dictionary in this window */
                uint32_t we = i + 3 + 400; if (we > n) we = n;
                const char *ds = (const char *)buf + i + 3, *de = (const char *)buf + we;
                const char *t = find_key(ds, de, "Type");
                const char *sx = NULL;
                for (const char *s = ds; s + 6 <= de; s++) if (*s == 's' && k_memcmp(s, "stream", 6) == 0) { sx = s; break; }
                if (t && sx && t < sx) {
                    t = skip_ws(t, de);
                    if (t + 7 <= de && k_memcmp(t, "/ObjStm", 7) == 0 && p->nstm < PDF_MAX_OBJSTM) {
                        uint32_t k;
                        for (k = 0; k < p->nstm && p->stm[k] != num; k++) {}
                        if (k == p->nstm) p->stm[p->nstm++] = num;
                    }
                }
            } else if (buf[i] == '/' && buf[i + 1] == 'R' && buf[i + 2] == 'o' && buf[i + 3] == 'o' && buf[i + 4] == 't' && is_delim(buf[i + 5])) {
                uint32_t r = parse_ref((const char *)buf + i + 5, (const char *)buf + n);
                if (r) p->root = r;                       /* last trailer wins */
            }
        }
        if (last) break;
        /* keep a 48-byte overlap so tokens on the chunk edge are seen */
        k_memcpy(buf, buf + n - 48, 48);
        base += n - 48;
        keep = 48;
    }
    os_free(buf);
}

PDF_SEC static void index_objstm(pdf_t *p) {
    for (uint32_t si = 0; si < p->nstm; si++) {
        uint32_t len = 0;
        uint32_t x = xget(p, p->stm[si]);
        if (!x || (x & XREF_STM)) continue;
        uint32_t got = 0;
        if (read_at(p, x - 1, p->obuf, 512, &got) != 0) continue;
        p->obuf[got] = 0;
        const char *e = p->obuf + got;
        const char *nv = find_key(p->obuf, e, "N");
        int ok;
        uint32_t cnt = nv ? parse_uint(&nv, e, &ok) : 0;
        if (cnt == 0 || cnt > 4095) continue;
        uint8_t *d = get_stream_at(p, x - 1, 1024u * 1024u, &len, 0);
        if (!d) continue;
        const char *s = (const char *)d, *de = s + len;
        for (uint32_t i = 0; i < cnt; i++) {
            uint32_t num = parse_uint(&s, de, &ok); if (!ok) break;
            (void)parse_uint(&s, de, &ok);          if (!ok) break;
            if (num && !xget(p, num)) {              /* direct definitions take precedence */
                if (xset(p, num, XREF_STM | (si << 12) | i) != 0) break;
            }
        }
        os_free(d);
    }
}

/* ------------------------------------------------------------ open: pages */
PDF_SEC static void add_page(epub_book_t *b, uint32_t num) {
    if (b->chapter_count >= b->chapter_cap) return;
    epub_chapter_t *c = &b->chapters[b->chapter_count++];
    k_memset(c, 0, sizeof(*c));
    c->local_off = num;
    c->uncomp_size = 4096;
    /* "עמוד N" */
    static const char pg[] = "\xD7\xA2\xD7\x9E\xD7\x95\xD7\x93 ";
    k_strlcpy(c->title, pg, sizeof(c->title));
    k_u32_to_str(b->chapter_count, c->title + sizeof(pg) - 1);
}

PDF_SEC static int is_page_dict(const char *d, const char *e) {
    const char *t = find_key(d, e, "Type");
    if (!t) return find_key(d, e, "Contents") != NULL && find_key(d, e, "Kids") == NULL;
    t = skip_ws(t, e);
    return t + 5 <= e && k_memcmp(t, "/Page", 5) == 0 && (t + 5 == e || is_delim(t[5]));
}

PDF_SEC static void walk(pdf_t *p, epub_book_t *b, uint32_t num, int depth, uint32_t *budget) {
    if (depth > 16 || *budget == 0 || b->chapter_count >= b->chapter_cap) return;
    (*budget)--;
    uint32_t n = get_obj(p, num);
    if (!n) return;
    const char *e = p->obuf + n;
    const char *k = find_key(p->obuf, e, "Kids");
    if (!k) { if (is_page_dict(p->obuf, e)) add_page(b, num); return; }
    /* Kids may be an indirect array */
    uint32_t kr = parse_ref(k, e);
    if (kr) { n = get_obj(p, kr); k = p->obuf; e = p->obuf + n; }
    k = skip_ws(k, e);
    if (k >= e || *k != '[') return;
    const char *ke = value_end(k, e);
    /* copy the kid list: p->obuf is reused by the recursion */
    uint32_t cnt = 0;
    for (const char *s = k; s < ke; s++) if (*s == 'R') cnt++;
    if (!cnt) return;
    uint32_t *kids = (uint32_t *)os_alloc(cnt * 4u);
    if (!kids) return;
    uint32_t m = 0;
    const char *s = k + 1;
    while (s < ke && m < cnt) {
        int ok1, ok2;
        uint32_t a = parse_uint(&s, ke, &ok1);
        if (!ok1) { s++; continue; }
        (void)parse_uint(&s, ke, &ok2);
        s = skip_ws(s, ke);
        if (ok2 && s < ke && *s == 'R') { kids[m++] = a; s++; }
    }
    for (uint32_t i = 0; i < m; i++) walk(p, b, kids[i], depth + 1, budget);
    os_free(kids);
}

/* ------------------------------------------------------------ public: open/close */
void pdf_close(epub_book_t *book) PDF_SEC;
void pdf_close(epub_book_t *book) {
    pdf_t *p = (pdf_t *)book->pdf;
    if (!p) return;
    for (uint32_t i = 0; i < PDF_MAX_FONTS; i++) {
        if (p->font[i].map) os_free(p->font[i].map);
        if (p->font[i].simple) os_free(p->font[i].simple);
    }
    if (p->c_data) os_free(p->c_data);
    if (p->xoff) os_free(p->xoff);
    if (p->stm) os_free(p->stm);
    if (p->obuf) os_free(p->obuf);
    os_free(p);
    book->pdf = NULL;
}

int pdf_open(epub_book_t *book, SFS_HANDLE h, uint32_t fsize, epub_stage_fn cb, void *ctx) PDF_SEC;
int pdf_open(epub_book_t *book, SFS_HANDLE h, uint32_t fsize, epub_stage_fn cb, void *ctx) {
    pdf_t *p = (pdf_t *)os_alloc(sizeof(pdf_t));
    if (!p) return EPUB_ERR_NO_MEM;
    k_memset(p, 0, sizeof(*p));
    book->pdf = p;
    p->h = h; p->fsize = fsize;
    p->obuf = (char *)os_alloc(PDF_OBUF + 1);
    p->stm = (uint32_t *)os_alloc(PDF_MAX_OBJSTM * 4u);
    if (!p->obuf || !p->stm) return EPUB_ERR_NO_MEM;

    if (cb) cb(ctx, 20);
    scan_file(p);
    if (!p->nobj) return EPUB_ERR_NOT_ZIP;
    if (cb) cb(ctx, 30);
    index_objstm(p);

    /* page tree */
    uint32_t want = 0;
    if (p->root) {
        uint32_t n = get_obj(p, p->root);
        const char *pv = n ? find_key(p->obuf, p->obuf + n, "Pages") : NULL;
        uint32_t pages = pv ? parse_ref(pv, p->obuf + n) : 0;
        if (pages) {
            n = get_obj(p, pages);
            const char *cv = n ? find_key(p->obuf, p->obuf + n, "Count") : NULL;
            int ok;
            want = cv ? parse_uint(&cv, p->obuf + n, &ok) : 0;
            if (want == 0) want = PDF_MAX_PAGES;
            if (want > PDF_MAX_PAGES) want = PDF_MAX_PAGES;
            book->chapters = (epub_chapter_t *)os_alloc(want * sizeof(epub_chapter_t));
            if (!book->chapters) return EPUB_ERR_NO_MEM;
            book->chapter_cap = (uint16_t)want;
            if (cb) cb(ctx, 31);
            uint32_t budget = 4u * PDF_MAX_PAGES + 64u;
            walk(p, book, pages, 0, &budget);
        }
    }
    if (book->chapter_count == 0) {                 /* fallback: /Type/Page objects in number order */
        if (!book->chapters) {
            book->chapters = (epub_chapter_t *)os_alloc(PDF_MAX_PAGES * sizeof(epub_chapter_t));
            if (!book->chapters) return EPUB_ERR_NO_MEM;
            book->chapter_cap = PDF_MAX_PAGES;
        }
        if (cb) cb(ctx, 32);
        uint32_t lim = p->nobj < 40000u ? p->nobj : 40000u;
        for (uint32_t i = 1; i < lim && book->chapter_count < book->chapter_cap; i++) {
            if (!p->xoff[i]) continue;
            uint32_t n = get_obj(p, i);
            if (n && is_page_dict(p->obuf, p->obuf + n)) add_page(book, i);
        }
    }
    if (book->chapter_count == 0) return EPUB_ERR_NO_CONTENT;
    for (uint16_t i = 0; i < book->chapter_count; i++) book->total_uncomp += book->chapters[i].uncomp_size;

    /* title from /Info is often absent or UTF-16: use the file name (set by the caller) */
    return EPUB_OK;
}

/* ------------------------------------------------------------ fonts */
PDF_SEC static uint32_t hexval(const char *s, const char *e, uint32_t *nd) {
    uint32_t v = 0; *nd = 0;
    while (s < e && *s != '>') {
        char c = *s++;
        int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (d < 0) continue;
        if (*nd < 8) v = (v << 4) | (uint32_t)d;
        (*nd)++;
    }
    return v;
}

/* first UTF-16 unit of a <hex> destination (surrogates -> '?') */
PDF_SEC static uint16_t hexdst(const char *s, const char *e) {
    uint32_t nd, v = hexval(s, e, &nd);
    if (nd > 4) {                       /* keep the first 4 digits */
        uint32_t sh = (nd > 8 ? 8 : nd) - 4;
        v >>= 4 * sh;
    }
    v &= 0xFFFF;
    if (v >= 0xD800 && v <= 0xDFFF) v = '?';
    return (uint16_t)v;
}

PDF_SEC static void map_add(font_t *f, uint32_t lo, uint32_t hi, uint16_t dst) {
    if (f->nmap >= PDF_MAX_MAPS || lo > 0xFFFF || hi > 0xFFFF || hi < lo) return;
    cmap_t *m = &f->map[f->nmap++];
    m->lo = (uint16_t)lo; m->hi = (uint16_t)hi; m->dst = dst; m->pad = 0;
}

PDF_SEC static void parse_cmap(font_t *f, const char *s, const char *e) {
    f->map = (cmap_t *)os_alloc(PDF_MAX_MAPS * sizeof(cmap_t));
    if (!f->map) return;
    int mode = 0;                       /* 1 bfchar, 2 bfrange */
    while (s < e) {
        s = skip_ws(s, e);
        if (s >= e) break;
        if (*s == 'b' || *s == 'e') {
            const char *t = s;
            while (t < e && !is_delim(*t)) t++;
            uint32_t l = (uint32_t)(t - s);
            if (l == 11 && k_memcmp(s, "beginbfchar", 11) == 0) mode = 1;
            else if (l == 12 && k_memcmp(s, "beginbfrange", 12) == 0) mode = 2;
            else if (l >= 9 && k_memcmp(s, "endbf", 5) == 0) mode = 0;
            s = t;
            continue;
        }
        if (*s == '<' && mode) {
            uint32_t nd;
            uint32_t a = hexval(s + 1, e, &nd);
            if (nd > 2) f->two_byte = 1;
            while (s < e && *s != '>') s++;
            s = skip_ws(s + 1, e);
            if (mode == 1) {
                if (s < e && *s == '<') { map_add(f, a, a, hexdst(s + 1, e)); while (s < e && *s != '>') s++; s++; }
                else { while (s < e && !is_ws(*s)) s++; }       /* /name destination: skip */
                continue;
            }
            if (s >= e || *s != '<') continue;
            uint32_t b = hexval(s + 1, e, &nd);
            while (s < e && *s != '>') s++;
            s = skip_ws(s + 1, e);
            if (s < e && *s == '<') {
                uint16_t d = hexdst(s + 1, e);
                /* a range may not carry into the next byte; split it per 256 like the spec */
                map_add(f, a, b, d);
                while (s < e && *s != '>') s++;
                s++;
            } else if (s < e && *s == '[') {
                s++;
                for (uint32_t c = a; c <= b && s < e; c++) {
                    s = skip_ws(s, e);
                    if (s >= e || *s != '<') break;
                    map_add(f, c, c, hexdst(s + 1, e));
                    while (s < e && *s != '>') s++;
                    s++;
                }
                while (s < e && *s != ']') s++;
                s++;
            }
            continue;
        }
        s++;
    }
    /* insertion sort by lo (n <= 3072) */
    for (uint32_t i = 1; i < f->nmap; i++) {
        cmap_t t = f->map[i];
        int32_t j = (int32_t)i - 1;
        while (j >= 0 && f->map[j].lo > t.lo) { f->map[j + 1] = f->map[j]; j--; }
        f->map[j + 1] = t;
    }
    f->has_map = f->nmap > 0;
}

PDF_SEC static uint16_t glyph_name(const char *s, const char *e) {
    uint32_t l = (uint32_t)(e - s);
    if (l == 1) return (uint8_t)s[0];
    if (l == 7 && k_memcmp(s, "uni", 3) == 0) { uint32_t nd; return (uint16_t)hexval(s + 3, e, &nd); }
    if (l == 9 && k_memcmp(s, "afii576", 7) == 0 && is_dig(s[7]) && is_dig(s[8])) {
        uint32_t v = 57600u + (uint32_t)(s[7] - '0') * 10u + (uint32_t)(s[8] - '0');
        if (v >= 57664u && v <= 57690u) return (uint16_t)(0x05D0 + v - 57664u);
    }
    if (l == 5 && k_memcmp(s, "space", 5) == 0) return ' ';
    if (l == 6 && k_memcmp(s, "period", 6) == 0) return '.';
    if (l == 5 && k_memcmp(s, "comma", 5) == 0) return ',';
    if (l == 6 && k_memcmp(s, "hyphen", 6) == 0) return '-';
    return 0;
}

PDF_SEC static void parse_differences(font_t *f, const char *s, const char *e) {
    f->simple = (uint16_t *)os_alloc(256 * 2);
    if (!f->simple) return;
    for (uint32_t i = 0; i < 256; i++) f->simple[i] = (uint16_t)i;
    uint32_t code = 0;
    while (s < e) {
        s = skip_ws(s, e);
        if (s >= e || *s == ']') break;
        if (is_dig(*s)) { int ok; code = parse_uint(&s, e, &ok); continue; }
        if (*s == '/') {
            const char *t = ++s;
            while (t < e && !is_delim(*t)) t++;
            uint16_t u = glyph_name(s, t);
            if (code < 256 && u) f->simple[code] = u;
            code++;
            s = t;
            continue;
        }
        s++;
    }
}

PDF_SEC static void load_font(pdf_t *p, font_t *f, uint32_t num) {
    uint32_t n = get_obj(p, num);
    if (!n) return;
    const char *e = p->obuf + n;
    const char *st = find_key(p->obuf, e, "Subtype");
    if (st) { st = skip_ws(st, e); if (st + 6 <= e && k_memcmp(st, "/Type0", 6) == 0) f->two_byte = 1; }
    const char *tu = find_key(p->obuf, e, "ToUnicode");
    uint32_t tur = tu ? parse_ref(tu, e) : 0;
    /* /Encoding << /Differences [...] >> (inline or indirect) */
    uint32_t encr = 0;
    const char *en = find_key(p->obuf, e, "Encoding");
    char *diff = NULL; uint32_t dlen = 0;
    if (en) {
        encr = parse_ref(en, e);
        const char *d = encr ? NULL : find_key(en, value_end(en, e), "Differences");
        if (d) {
            const char *de = value_end(d, e);
            dlen = (uint32_t)(de - d);
            diff = (char *)os_alloc(dlen + 1);
            if (diff) { k_memcpy(diff, d, dlen); diff[dlen] = 0; }
        }
    }
    if (encr && !diff) {
        uint32_t m = get_obj(p, encr);
        const char *d = m ? find_key(p->obuf, p->obuf + m, "Differences") : NULL;
        if (d) {
            const char *de = value_end(d, p->obuf + m);
            dlen = (uint32_t)(de - d);
            diff = (char *)os_alloc(dlen + 1);
            if (diff) { k_memcpy(diff, d, dlen); diff[dlen] = 0; }
        }
    }
    if (diff) {
        const char *d = skip_ws(diff, diff + dlen);
        if (d < diff + dlen && *d == '[') d++;
        parse_differences(f, d, diff + dlen);
        os_free(diff);
    }
    if (tur) {
        uint32_t clen = 0;
        uint8_t *cm = get_stream(p, tur, 256u * 1024u, &clen);
        if (cm) { parse_cmap(f, (const char *)cm, (const char *)cm + clen); os_free(cm); }
    }
}

PDF_SEC static void free_fonts(pdf_t *p) {
    for (uint32_t i = 0; i < PDF_MAX_FONTS; i++) {
        if (p->font[i].map) os_free(p->font[i].map);
        if (p->font[i].simple) os_free(p->font[i].simple);
        k_memset(&p->font[i], 0, sizeof(font_t));
    }
    p->nfont = 0;
}

/* collects /Font entries of the page (inherited /Resources followed) */
PDF_SEC static void load_page_fonts(pdf_t *p, uint32_t page) {
    uint32_t node = page, res_ref = 0;
    const char *rv = NULL, *e = NULL;
    for (int depth = 0; depth < 10 && node; depth++) {
        uint32_t n = get_obj(p, node);
        if (!n) return;
        e = p->obuf + n;
        rv = find_key(p->obuf, e, "Resources");
        if (rv) break;
        const char *pv = find_key(p->obuf, e, "Parent");
        node = pv ? parse_ref(pv, e) : 0;
    }
    if (!rv) return;
    res_ref = parse_ref(rv, e);
    if (res_ref) { uint32_t n = get_obj(p, res_ref); rv = p->obuf; e = p->obuf + n; }
    const char *fv = find_key(rv, e, "Font");
    if (!fv) return;
    uint32_t fr = parse_ref(fv, e);
    if (fr) { uint32_t n = get_obj(p, fr); fv = p->obuf; e = p->obuf + n; }
    fv = skip_ws(fv, e);
    if (fv + 2 > e || fv[0] != '<' || fv[1] != '<') return;
    const char *fe = value_end(fv, e);
    /* copy "name -> objnum" pairs first: load_font() reuses p->obuf */
    uint32_t nums[PDF_MAX_FONTS];
    uint32_t cnt = 0;
    const char *s = fv + 2;
    while (s < fe && cnt < PDF_MAX_FONTS) {
        s = skip_ws(s, fe);
        if (s >= fe || *s != '/') { s++; continue; }
        const char *t = ++s;
        while (t < fe && !is_delim(*t)) t++;
        uint32_t r = parse_ref(t, fe);
        if (r) {
            uint32_t l = (uint32_t)(t - s);
            if (l > 15) l = 15;
            k_memcpy(p->font[cnt].name, s, l);
            p->font[cnt].name[l] = 0;
            nums[cnt++] = r;
        }
        s = value_end(t, fe);
    }
    p->nfont = cnt;
    for (uint32_t i = 0; i < cnt; i++) load_font(p, &p->font[i], nums[i]);
}

PDF_SEC static uint16_t font_map(const font_t *f, uint32_t code) {
    if (f && f->has_map) {
        uint32_t lo = 0, hi = f->nmap;
        while (lo < hi) {               /* last range with .lo <= code */
            uint32_t mid = (lo + hi) / 2;
            if (f->map[mid].lo <= code) lo = mid + 1; else hi = mid;
        }
        for (uint32_t k = lo; k > 0 && lo - k < 8; k--) {
            const cmap_t *m = &f->map[k - 1];
            if (code >= m->lo && code <= m->hi) return (uint16_t)(m->dst + (code - m->lo));
        }
        if (f->two_byte) return 0;
    }
    if (f && f->two_byte) return 0;
    if (f && f->simple && code < 256) return f->simple[code];
    if (code >= 0x20 && code < 0x7F) return (uint16_t)code;
    if (code >= 0xA0 && code <= 0xFF) return (uint16_t)code;
    if (code == 0x93 || code == 0x94) return '"';
    if (code == 0x91 || code == 0x92) return '\'';
    if (code == 0x96 || code == 0x97) return '-';
    return 0;
}

/* ------------------------------------------------------------ text extraction */
typedef struct {
    char    *o;
    uint32_t n, cap;
    const font_t *font;
    int32_t  lead;      /* smallest line advance seen (1/100 units), 0 = unknown */
    int32_t  ty;        /* current line y (1/100 units) */
    uint8_t  have_y, pend;   /* pend: 0 none, 1 space, 2 soft line, 3 paragraph */
} tx_t;

PDF_SEC static void out_byte(tx_t *t, char c) { if (t->n + 1 < t->cap) t->o[t->n++] = c; }

PDF_SEC static void out_cp(tx_t *t, uint16_t cp) {
    if (cp == 0 || cp == 0xFEFF || cp == 0xFFFD) return;
    if (cp == '\t' || cp == 0xA0 || cp == '\r' || cp == '\n') cp = ' ';
    if (cp < 0x20) return;
    if (t->pend && t->n > 0) {
        char last = t->o[t->n - 1];
        if (t->pend == 3) { if (last != '\n') out_byte(t, '\n'); }
        else if (t->pend == 2) out_byte(t, '\x02');          /* soft line, resolved later */
        else if (last != ' ' && last != '\n' && cp != ' ') out_byte(t, ' ');
    }
    t->pend = 0;
    if (cp == ' ' && (t->n == 0 || t->o[t->n - 1] == ' ' || t->o[t->n - 1] == '\n')) return;
    if (t->n + 4 >= t->cap) return;
    if (cp < 0x80) t->o[t->n++] = (char)cp;
    else if (cp < 0x800) { t->o[t->n++] = (char)(0xC0 | (cp >> 6)); t->o[t->n++] = (char)(0x80 | (cp & 0x3F)); }
    else { t->o[t->n++] = (char)(0xE0 | (cp >> 12)); t->o[t->n++] = (char)(0x80 | ((cp >> 6) & 0x3F)); t->o[t->n++] = (char)(0x80 | (cp & 0x3F)); }
}

PDF_SEC static void show_bytes(tx_t *t, const uint8_t *s, uint32_t n) {
    const font_t *f = t->font;
    if (f && f->two_byte) {
        for (uint32_t i = 0; i + 1 < n; i += 2) out_cp(t, font_map(f, ((uint32_t)s[i] << 8) | s[i + 1]));
    } else {
        for (uint32_t i = 0; i < n; i++) out_cp(t, font_map(f, s[i]));
    }
}

/* decodes a (literal) or <hex> string at s into buf; returns end pointer */
PDF_SEC static const char *read_string(const char *s, const char *e, uint8_t *buf, uint32_t cap, uint32_t *len) {
    uint32_t n = 0;
    if (*s == '<') {
        s++;
        int hi = -1;
        while (s < e && *s != '>') {
            char c = *s++;
            int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
            if (d < 0) continue;
            if (hi < 0) hi = d; else { if (n < cap) buf[n++] = (uint8_t)(hi << 4 | d); hi = -1; }
        }
        if (hi >= 0 && n < cap) buf[n++] = (uint8_t)(hi << 4);
        *len = n;
        return s < e ? s + 1 : e;
    }
    s++;
    int depth = 1;
    while (s < e) {
        char c = *s++;
        if (c == '\\' && s < e) {
            char x = *s++;
            if (x >= '0' && x <= '7') {
                uint32_t v = (uint32_t)(x - '0');
                for (int k = 0; k < 2 && s < e && *s >= '0' && *s <= '7'; k++) v = v * 8u + (uint32_t)(*s++ - '0');
                c = (char)v;
            } else if (x == 'n') c = '\n'; else if (x == 'r') c = '\r'; else if (x == 't') c = '\t';
            else if (x == 'b') c = '\b'; else if (x == 'f') c = '\f';
            else if (x == '\r' || x == '\n') { if (x == '\r' && s < e && *s == '\n') s++; continue; }
            else c = x;
        } else if (c == '(') depth++;
        else if (c == ')') { if (--depth == 0) break; }
        if (n < cap) buf[n++] = (uint8_t)c;
    }
    *len = n;
    return s;
}

/* number token -> value * 100 */
PDF_SEC static int32_t num100(const char *s, const char *e) {
    int neg = 0; int32_t v = 0; int frac = -1;
    if (s < e && (*s == '-' || *s == '+')) { neg = *s == '-'; s++; }
    for (; s < e; s++) {
        if (*s == '.') { if (frac >= 0) break; frac = 0; continue; }
        if (!is_dig(*s)) break;
        if (frac >= 0) { if (frac < 2) { v = v * 10 + (*s - '0'); frac++; } }
        else if (v < 20000000) v = v * 10 + (*s - '0');
    }
    if (frac < 0) frac = 0;
    while (frac < 2) { v *= 10; frac++; }
    return neg ? -v : v;
}

PDF_SEC static void line_move(tx_t *t, int32_t dy) {
    if (dy < 0) dy = -dy;
    if (dy == 0) { if (!t->pend) t->pend = 1; return; }
    if (t->lead == 0 || dy < t->lead) t->lead = dy;
    uint8_t k = (dy * 10 > t->lead * 17) ? 3 : 2;    /* > 1.7 x leading: new paragraph */
    if (k > t->pend) t->pend = k;
}

#define MAX_OPS 6

PDF_SEC static void run_content(pdf_t *p, tx_t *t, const char *s, const char *e, uint8_t *sbuf) {
    const char *op_s[MAX_OPS]; const char *op_e[MAX_OPS];
    uint32_t nops = 0;
    const char *str = NULL;              /* last string operand (raw) */
    int in_arr = 0;
    while (s < e) {
        s = skip_ws(s, e);
        if (s >= e) break;
        char c = *s;
        if (c == '(' || (c == '<' && (s + 1 >= e || s[1] != '<'))) {
            uint32_t n;
            const char *ns = read_string(s, e, sbuf, 4096, &n);
            if (in_arr) show_bytes(t, sbuf, n); else str = s;
            s = ns;
            continue;
        }
        if (c == '[') { in_arr = 1; s++; nops = 0; continue; }
        if (c == ']') { in_arr = 0; s++; continue; }
        if (c == '<' || c == '>') { s += 2; continue; }   /* inline dict delimiters */
        if (c == '{' || c == '}' || c == ')') { s++; continue; }
        const char *te = s + 1;
        while (te < e && !is_delim(*te)) te++;
        if (c == '/' || is_dig(c) || c == '-' || c == '+' || c == '.') {
            if (in_arr) {
                if (c != '/' && num100(s, te) < -25000) { if (!t->pend) t->pend = 1; }  /* kerning gap > 0.25 em */
            } else {
                if (nops == MAX_OPS) { for (uint32_t i = 1; i < MAX_OPS; i++) { op_s[i - 1] = op_s[i]; op_e[i - 1] = op_e[i]; } nops--; }
                op_s[nops] = s; op_e[nops] = te; nops++;
            }
            s = te;
            continue;
        }
        /* operator */
        uint32_t l = (uint32_t)(te - s);
        if (l == 2 && s[0] == 'T') {
            char o = s[1];
            if (o == 'j' && str) { uint32_t n; read_string(str, e, sbuf, 4096, &n); show_bytes(t, sbuf, n); }
            else if (o == 'f' && nops >= 2 && op_s[nops - 2][0] == '/') {
                const char *nm = op_s[nops - 2] + 1;
                uint32_t nl = (uint32_t)(op_e[nops - 2] - nm);
                t->font = NULL;
                for (uint32_t i = 0; i < p->nfont; i++)
                    if (k_strlen(p->font[i].name) == nl && k_memcmp(p->font[i].name, nm, nl) == 0) { t->font = &p->font[i]; break; }
            } else if ((o == 'd' || o == 'D') && nops >= 2) {
                int32_t dy = num100(op_s[nops - 1], op_e[nops - 1]);
                int32_t dx = num100(op_s[nops - 2], op_e[nops - 2]);
                t->ty += dy;
                if (dy) line_move(t, dy); else if (dx > 100 || dx < -100) { if (!t->pend) t->pend = 1; }
            } else if (o == 'm' && nops >= 6) {
                int32_t y = num100(op_s[nops - 1], op_e[nops - 1]);
                if (t->have_y) line_move(t, y - t->ty); else if (t->n) t->pend = 3;
                t->ty = y; t->have_y = 1;
            } else if (o == '*') line_move(t, t->lead ? t->lead : 1200);
        } else if (l == 1 && (s[0] == '\'' || s[0] == '"') && str) {
            line_move(t, t->lead ? t->lead : 1200);
            uint32_t n; read_string(str, e, sbuf, 4096, &n); show_bytes(t, sbuf, n);
        } else if (l == 2 && s[0] == 'B' && s[1] == 'I') {
            /* inline image: skip to whitespace "EI" whitespace */
            const char *q = te;
            while (q + 3 < e && !(is_ws(q[0]) && q[1] == 'E' && q[2] == 'I' && is_delim(q[3]))) q++;
            te = q + 3 < e ? q + 3 : e;
        } else if (l == 2 && s[0] == 'B' && s[1] == 'T') {
            if (t->n && !t->pend) t->pend = 1;
        }
        nops = 0;
        str = NULL;
        s = te;
    }
}

/* ------------------------------------------------------------ visual-order Hebrew */
PDF_SEC static int heb_letter(uint32_t c) { return c >= 0x05D0 && c <= 0x05EA; }
PDF_SEC static int heb_final(uint32_t c) { return c == 0x05DA || c == 0x05DD || c == 0x05DF || c == 0x05E3 || c == 0x05E5; }

PDF_SEC static uint32_t u8_dec(const char *s, uint32_t *step) {
    uint8_t c = (uint8_t)s[0];
    if (c < 0x80) { *step = 1; return c; }
    if ((c & 0xE0) == 0xC0) { *step = 2; return ((uint32_t)(c & 0x1F) << 6) | (s[1] & 0x3F); }
    *step = 3; return ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (s[2] & 0x3F);
}

/* +1 per final letter at a word end, -1 per final letter at a word start */
PDF_SEC static int32_t order_score(const char *s, uint32_t n) {
    int32_t sc = 0;
    uint32_t prev = ' ', i = 0;
    while (i < n) {
        uint32_t st, c = u8_dec(s + i, &st);
        uint32_t nx = ' ';
        if (i + st < n) { uint32_t s2; nx = u8_dec(s + i + st, &s2); }
        if (heb_final(c)) {
            if (heb_letter(prev) && !heb_letter(nx)) sc++;
            else if (!heb_letter(prev) && heb_letter(nx)) sc--;
        }
        prev = c; i += st;
    }
    return sc;
}

PDF_SEC static int ltr_char(uint32_t c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

PDF_SEC static void rev_u32(uint32_t *a, uint32_t i, uint32_t j) {     /* [i, j) */
    while (i + 1 < j) { uint32_t t = a[i]; a[i] = a[j - 1]; a[j - 1] = t; i++; j--; }
}

/* reverse one visual line in place (same byte length: code points are only reordered) */
PDF_SEC static void reverse_line(char *s, uint32_t n, uint32_t *cp) {
    uint32_t m = 0, i = 0;
    while (i < n && m < 1024) { uint32_t st; cp[m++] = u8_dec(s + i, &st); i += st; }
    if (i < n) return;                       /* too long: leave as is */
    rev_u32(cp, 0, m);
    for (uint32_t k = 0; k < m; ) {          /* restore LTR runs (numbers, Latin) */
        if (!ltr_char(cp[k])) {
            if (cp[k] == '(') cp[k] = ')'; else if (cp[k] == ')') cp[k] = '(';
            else if (cp[k] == '[') cp[k] = ']'; else if (cp[k] == ']') cp[k] = '[';
            k++; continue;
        }
        uint32_t j = k;
        while (j < m && (ltr_char(cp[j]) || ((cp[j] == '.' || cp[j] == ',' || cp[j] == ':' || cp[j] == '-' || cp[j] == '/') && j + 1 < m && ltr_char(cp[j + 1])))) j++;
        rev_u32(cp, k, j);
        k = j;
    }
    uint32_t o = 0;
    for (uint32_t k = 0; k < m; k++) {
        uint32_t c = cp[k];
        if (c < 0x80) s[o++] = (char)c;
        else if (c < 0x800) { s[o++] = (char)(0xC0 | (c >> 6)); s[o++] = (char)(0x80 | (c & 0x3F)); }
        else { s[o++] = (char)(0xE0 | (c >> 12)); s[o++] = (char)(0x80 | ((c >> 6) & 0x3F)); s[o++] = (char)(0x80 | (c & 0x3F)); }
    }
}

PDF_SEC static void finish_text(char *s, uint32_t n) {
    if (order_score(s, n) < 0) {
        uint32_t *cp = (uint32_t *)os_alloc(1024 * 4);
        if (cp) {
            uint32_t a = 0;
            for (uint32_t i = 0; i <= n; i++) {
                if (i == n || s[i] == '\n' || s[i] == '\x02') { if (i > a) reverse_line(s + a, i - a, cp); a = i + 1; }
            }
            os_free(cp);
        }
    }
    for (uint32_t i = 0; i < n; i++) if (s[i] == '\x02') s[i] = ' ';
}

/* ------------------------------------------------------------ public: page */
int pdf_load_page(epub_book_t *book, uint16_t idx) PDF_SEC;
int pdf_load_page(epub_book_t *book, uint16_t idx) {
    pdf_t *p = (pdf_t *)book->pdf;
    if (!p || idx >= book->chapter_count) return EPUB_ERR_CHAPTER;
    if (book->clean_utf8) { os_free(book->clean_utf8); book->clean_utf8 = NULL; }
    book->clean_len = 0; book->line_count = 0; book->truncated = 0;
    uint32_t page = book->chapters[idx].local_off;

    free_fonts(p);
    load_page_fonts(p, page);

    /* content stream refs */
    uint32_t refs[32], nref = 0;
    uint32_t n = get_obj(p, page);
    const char *e = p->obuf + n;
    const char *cv = n ? find_key(p->obuf, e, "Contents") : NULL;
    if (cv) {
        uint32_t r = parse_ref(cv, e);
        const char *a = skip_ws(cv, e);
        if (r) {
            /* may be a reference to an array of references */
            uint32_t m = get_obj(p, r);
            const char *q = skip_ws(p->obuf, p->obuf + m);
            if (m && q < p->obuf + m && *q == '[') { cv = q; e = p->obuf + m; a = q; r = 0; }
            else refs[nref++] = r;
        }
        if (!r && a < e && *a == '[') {
            const char *ae = value_end(a, e), *s = a + 1;
            while (s < ae && nref < 32) {
                int ok1, ok2;
                uint32_t x = parse_uint(&s, ae, &ok1);
                if (!ok1) { s++; continue; }
                (void)parse_uint(&s, ae, &ok2);
                s = skip_ws(s, ae);
                if (ok2 && s < ae && *s == 'R') { refs[nref++] = x; s++; }
            }
        }
    }

    tx_t t;
    k_memset(&t, 0, sizeof(t));
    t.cap = PDF_OUT_CAP;
    t.o = (char *)os_alloc(t.cap + 8);
    uint8_t *sbuf = (uint8_t *)os_alloc(4096);
    if (!t.o || !sbuf) { os_free(t.o); os_free(sbuf); free_fonts(p); return EPUB_ERR_NO_MEM; }

    /* the operator stream may be split anywhere between the parts; parts are
     * joined in one buffer (capped) so tokens are never cut */
    uint32_t total = 0;
    uint8_t *parts[32]; uint32_t plen[32];
    for (uint32_t i = 0; i < nref; i++) {
        parts[i] = (total < PDF_OUT_CAP) ? get_stream(p, refs[i], PDF_OUT_CAP, &plen[i]) : NULL;
        if (!parts[i]) plen[i] = 0;
        total += plen[i] + 1;
    }
    char *cs = (total && total < 4u * PDF_OUT_CAP) ? (char *)os_alloc(total + 1) : NULL;
    if (cs) {
        uint32_t o = 0;
        for (uint32_t i = 0; i < nref; i++) if (parts[i]) { k_memcpy(cs + o, parts[i], plen[i]); o += plen[i]; cs[o++] = '\n'; }
        for (uint32_t i = 0; i < nref; i++) if (parts[i]) { os_free(parts[i]); parts[i] = NULL; }
        run_content(p, &t, cs, cs + o, sbuf);
        os_free(cs);
    } else {
        for (uint32_t i = 0; i < nref; i++) if (parts[i]) {
            run_content(p, &t, (const char *)parts[i], (const char *)parts[i] + plen[i], sbuf);
            os_free(parts[i]);
        }
    }
    os_free(sbuf);
    free_fonts(p);
    if (p->c_data) { os_free(p->c_data); p->c_data = NULL; }   /* do not keep a 1 MB ObjStm between pages */

    while (t.n > 0 && (t.o[t.n - 1] == '\n' || t.o[t.n - 1] == ' ' || t.o[t.n - 1] == '\x02')) t.n--;
    if (t.n >= PDF_OUT_CAP - 8) book->truncated = 1;
    finish_text(t.o, t.n);
    if (t.n == 0) {                       /* "—": image-only / unsupported page */
        t.o[0] = (char)0xE2; t.o[1] = (char)0x80; t.o[2] = (char)0x94; t.n = 3;
    }
    t.o[t.n] = 0;
    book->clean_utf8 = t.o;
    book->clean_len = t.n;
    book->cur_chapter = idx;
    return EPUB_OK;
}

/* ------------------------------------------------------------ page as image (scanned PDFs) */
#define PDF_IMG_RAW_MAX (3u * 1024u * 1024u + 512u * 1024u)

/* /Resources of a page (inherited from /Parent nodes); the dictionary text is left in p->obuf.
   Returns its length, 0 if none. */
PDF_SEC static uint32_t page_resources(pdf_t *p, uint32_t node, const char **rv) {
    for (int depth = 0; depth < 10 && node; depth++) {
        uint32_t n = get_obj(p, node);
        if (!n) return 0;
        const char *e = p->obuf + n, *r = find_key(p->obuf, e, "Resources");
        if (r) {
            uint32_t rr = parse_ref(r, e);
            if (rr) { n = get_obj(p, rr); *rv = p->obuf; return n; }
            *rv = r;
            return (uint32_t)(e - r);
        }
        const char *pv = find_key(p->obuf, e, "Parent");
        node = pv ? parse_ref(pv, e) : 0;
    }
    return 0;
}

/* object numbers of the /XObject entries of a resource dictionary (in p->obuf) */
PDF_SEC static uint32_t xobj_list(pdf_t *p, const char *rv, uint32_t rlen, uint32_t *out, uint32_t cap) {
    const char *e = rv + rlen, *xv = find_key(rv, e, "XObject");
    if (!xv) return 0;
    uint32_t xr = parse_ref(xv, e);
    if (xr) { uint32_t n = get_obj(p, xr); xv = p->obuf; e = p->obuf + n; }
    xv = skip_ws(xv, e);
    if (xv + 2 > e || xv[0] != '<' || xv[1] != '<') return 0;
    const char *xe = value_end(xv, e), *s = xv + 2;
    uint32_t cnt = 0;
    while (s < xe && cnt < cap) {
        s = skip_ws(s, xe);
        if (s >= xe || *s != '/') { s++; continue; }
        const char *t = ++s;
        while (t < xe && !is_delim(*t)) t++;
        uint32_t r = parse_ref(t, xe);
        if (r) out[cnt++] = r;
        s = value_end(t, xe);
    }
    return cnt;
}

PDF_SEC static int name_is(const char *v, const char *e, const char *nm) {
    v = skip_ws(v, e);
    uint32_t l = (uint32_t)k_strlen(nm);
    return v + 1 + l <= e && *v == '/' && k_memcmp(v + 1, nm, l) == 0 && (v + 1 + l == e || is_delim(v[1 + l]));
}

PDF_SEC static uint32_t dict_uint(pdf_t *p, const char *d, const char *e, const char *key, uint32_t dflt) {
    const char *v = find_key(d, e, key);
    if (!v) return dflt;
    int ok;
    uint32_t r = parse_uint(&v, e, &ok);
    (void)p;
    return ok ? r : dflt;
}

/* codec of one filter name at v */
PDF_SEC static int filter_kind(const char *v, const char *e) {
    if (name_is(v, e, "FlateDecode") || name_is(v, e, "Fl")) return 100;
    if (name_is(v, e, "DCTDecode") || name_is(v, e, "DCT")) return IMGF_DCT;
    if (name_is(v, e, "CCITTFaxDecode") || name_is(v, e, "CCF")) return IMGF_CCITT;
    if (name_is(v, e, "JBIG2Decode")) return IMGF_JBIG2;
    if (name_is(v, e, "JPXDecode")) return IMGF_JPX;
    return IMGF_OTHER;
}

/* fills ii from the image dictionary in p->obuf[0..n) */
PDF_SEC static void image_info(pdf_t *p, uint32_t n, img_info_t *ii) {
    const char *d = p->obuf, *e = p->obuf + n;
    k_memset(ii, 0, sizeof(*ii));
    ii->w = dict_uint(p, d, e, "Width", 0);
    ii->h = dict_uint(p, d, e, "Height", 0);
    ii->bpc = (uint8_t)dict_uint(p, d, e, "BitsPerComponent", 8);
    ii->ncomp = 1;
    const char *v = find_key(d, e, "ImageMask");
    if (v && k_memcmp(skip_ws(v, e), "true", 4) == 0) { ii->mask = 1; ii->bpc = 1; }
    v = find_key(d, e, "Decode");
    if (v) { v = skip_ws(v, e); if (v < e && *v == '[') { v = skip_ws(v + 1, e); if (v < e && *v == '1') ii->invert = 1; } }
    v = find_key(d, e, "ColorSpace");
    if (v) {
        const char *cv = skip_ws(v, e);
        if (cv < e && *cv == '[') cv = skip_ws(cv + 1, e);
        if (name_is(cv, e, "DeviceRGB") || name_is(cv, e, "CalRGB") || name_is(cv, e, "RGB")) ii->ncomp = 3;
        else if (name_is(cv, e, "DeviceCMYK") || name_is(cv, e, "CMYK")) ii->ncomp = 4;
        else if (name_is(cv, e, "Indexed") || name_is(cv, e, "I")) ii->indexed = 1;
        else if (name_is(cv, e, "ICCBased")) {
            const char *rv = cv; while (rv < e && *rv != ' ') rv++;
            uint32_t r = parse_ref(rv, e), nn = 3;
            /* /N of the ICC profile stream; this reuses p->obuf, so it is the last field read here
               (the caller reloads the image dictionary before reading the filter) */
            if (r) { uint32_t m = get_obj(p, r); nn = dict_uint(p, p->obuf, p->obuf + m, "N", 3); }
            ii->ncomp = (uint8_t)(nn == 1 || nn == 3 || nn == 4 ? nn : 3);
        }
    }
}

/* filter chain + decode parameters (image dictionary in p->obuf[0..n)) */
PDF_SEC static void image_filter(pdf_t *p, uint32_t n, img_info_t *ii) {
    const char *d = p->obuf, *e = p->obuf + n;
    ii->filter = IMGF_RAW;
    const char *v = find_key(d, e, "Filter");
    if (v) {
        const char *ve = value_end(v, e), *s = skip_ws(v, ve);
        if (s < ve && *s == '[') s++;
        int idx = 0;
        while (s < ve) {
            s = skip_ws(s, ve);
            if (s >= ve || *s != '/') break;
            int k = filter_kind(s, ve);
            if (k == 100) { if (idx == 0) ii->pre_flate = 1; else ii->filter = IMGF_OTHER; }
            else ii->filter = (uint8_t)k;
            s = value_end(s, ve);
            idx++;
        }
    }
    const char *dp = find_key(d, e, "DecodeParms");
    if (!dp) dp = find_key(d, e, "DP");
    if (dp) {
        const char *de = value_end(dp, e);
        int ok;
        const char *k = find_key(dp, de, "K");
        if (k) { k = skip_ws(k, de); int neg = (k < de && *k == '-'); if (neg) k++; uint32_t kv = parse_uint(&k, de, &ok); ii->k = (int8_t)(neg ? -(int32_t)kv : (int32_t)kv); }
        ii->cols = dict_uint(p, dp, de, "Columns", 0);
        ii->rows = dict_uint(p, dp, de, "Rows", 0);
        ii->predictor = (uint8_t)dict_uint(p, dp, de, "Predictor", 0);
        const char *b1 = find_key(dp, de, "BlackIs1");
        if (b1 && k_memcmp(skip_ws(b1, de), "true", 4) == 0) ii->black1 = 1;
        const char *al = find_key(dp, de, "EncodedByteAlign");
        if (al && k_memcmp(skip_ws(al, de), "true", 4) == 0) ii->align = 1;
        if (ii->filter == IMGF_RAW && ii->cols && ii->pre_flate == 0) ii->cols = 0;
    }
    if (ii->filter == IMGF_CCITT) { ii->bpc = 1; ii->ncomp = 1; }
}

/* The page's main picture (largest /Image XObject, also one level inside a /Form), decoded to grey,
 * ow pixels wide.  Returns IMG_OK, an IMG_ERR_* code, or 1 if the page has no picture. */
int pdf_page_image(epub_book_t *book, uint16_t idx, uint32_t ow, uint32_t max_bytes,
                   uint8_t **out, uint32_t *oh) PDF_SEC;
int pdf_page_image(epub_book_t *book, uint16_t idx, uint32_t ow, uint32_t max_bytes,
                   uint8_t **out, uint32_t *oh) {
    *out = NULL; *oh = 0;
    pdf_t *p = (pdf_t *)book->pdf;
    if (!p || idx >= book->chapter_count) return IMG_ERR_DATA;
    uint32_t list[24], n = 0, best = 0;
    uint64_t best_area = 0;
    const char *rv = NULL;
    uint32_t rl = page_resources(p, book->chapters[idx].local_off, &rv);
    if (rl) n = xobj_list(p, rv, rl, list, 16);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t m = get_obj(p, list[i]);
        const char *e = p->obuf + m, *st = find_key(p->obuf, e, "Subtype");
        if (!st) continue;
        if (name_is(st, e, "Image")) {
            uint64_t a = (uint64_t)dict_uint(p, p->obuf, e, "Width", 0) * dict_uint(p, p->obuf, e, "Height", 0);
            if (a > best_area) { best_area = a; best = list[i]; }
        } else if (name_is(st, e, "Form") && n < 24) {         /* scanners often wrap the page picture in a form */
            const char *fr = find_key(p->obuf, e, "Resources");
            if (!fr) continue;
            uint32_t frr = parse_ref(fr, e), fl;
            if (frr) { fl = get_obj(p, frr); fr = p->obuf; } else fl = (uint32_t)(e - fr);
            n += xobj_list(p, fr, fl, list + n, 24 - n);
        }
    }
    if (!best) return 1;
    img_info_t ii;
    uint32_t m = get_obj(p, best);
    image_info(p, m, &ii);
    m = get_obj(p, best);
    image_filter(p, m, &ii);
    if (!ii.w || !ii.h) return IMG_ERR_DATA;
    if (ii.filter == IMGF_JBIG2 || ii.filter == IMGF_JPX || ii.filter == IMGF_OTHER) return IMG_ERR_FMT;
    uint32_t x = xget(p, best);
    if (!x || (x & XREF_STM)) return IMG_ERR_DATA;
    uint32_t len = 0;
    uint8_t *raw = get_stream_at(p, x - 1, PDF_IMG_RAW_MAX, &len, 1);
    if (!raw) return IMG_ERR_MEM;
    int rc = img_decode(&ii, raw, len, ow, max_bytes, out, oh);
    os_free(raw);
    return rc;
}
