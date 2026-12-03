/* Universal document format loaders: TXT, RTF, DOCX, DOC (OLE2), HTML/FB2.
 * Lives in its own cave (.doc.text / .rodata -> 0x88EDA000..0x88EDC000).
 * No writable globals (.data/.bss must stay 0); all reads are byte loads (SCTLR.A=1).
 */
#include "epub.h"
#include "util.h"

#define DOC_SEC __attribute__((section(".doc.text")))

#define DOC_CHUNK_RAW   32768u
#define DOC_MAX_INMEM   (384u * 1024u)
#define DOC_MAX_XML     (1024u * 1024u)  /* DOCX word/document.xml (converted in place; ~5-8x the text) */
#define DOC_MAX_FAT     (109u * 128u)    /* all FAT sectors listed in the OLE header (files up to ~7 MB) */
#define DOC_MIN_PART    1024u            /* do not start a new heading-chapter before this many bytes */

enum { ENC_UTF8 = 0, ENC_UTF16LE = 1, ENC_UTF16BE = 2, ENC_CP1255 = 3 };

typedef struct {
    uint8_t  enc;
    uint8_t  skip_bom;
    uint8_t  pad[2];
    char    *text;        /* extracted UTF-8 for RTF/DOCX/DOC/HTML; NULL for streaming TXT */
    uint32_t text_len;
} doc_ctx_t;

DOC_SEC static uint16_t d_rd16(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

DOC_SEC static uint32_t d_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

DOC_SEC static int d_read_at(SFS_HANDLE h, uint32_t fsize, uint32_t off, void *buf, uint32_t len, uint32_t *got) {
    uint32_t g = 0;
    if (got) *got = 0;
    if (off >= fsize) return -1;
    if (len > fsize - off) len = fsize - off;
    if (FN_SFS_SetFilePointer(h, (int64_t)off, SFS_SEEK_BEGIN) != 0) return -1;
    if (FN_SFS_ReadFile(h, buf, len, &g, NULL) != 0) return -1;
    if (got) *got = g;
    return 0;
}

DOC_SEC static uint32_t d_put_utf8(char *dst, uint32_t out, uint32_t cap, uint32_t cp) {
    if (cp == 0 || out + 4u >= cap) return out;
    if (cp < 0x80u) {
        dst[out++] = (char)cp;
    } else if (cp < 0x800u) {
        dst[out++] = (char)(0xC0u | (cp >> 6));
        dst[out++] = (char)(0x80u | (cp & 0x3Fu));
    } else if (cp < 0x10000u) {
        dst[out++] = (char)(0xE0u | (cp >> 12));
        dst[out++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        dst[out++] = (char)(0x80u | (cp & 0x3Fu));
    } else if (cp <= 0x10FFFFu) {
        dst[out++] = (char)(0xF0u | (cp >> 18));
        dst[out++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        dst[out++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        dst[out++] = (char)(0x80u | (cp & 0x3Fu));
    }
    return out;
}

DOC_SEC static uint16_t cp1255_to_u16(uint8_t b) {
    if (b < 0x80u) return b;
    if (b >= 0xE0u && b <= 0xFAu) return (uint16_t)(0x05D0u + (b - 0xE0u));
    if (b == 0xA4u) return 0x20AAu; /* NIS sign */
    if (b >= 0xC0u && b <= 0xC9u) return (uint16_t)(0x05B0u + (b - 0xC0u));
    if (b >= 0xCAu && b <= 0xCBu) return (uint16_t)(0x05B0u + (b - 0xC0u));
    if (b == 0xCCu) return 0x05BCu;
    if (b == 0xD4u) return 0x05F0u;
    if (b == 0xD5u) return 0x05F1u;
    if (b == 0xD6u) return 0x05F2u;
    if (b == 0xD7u) return 0x05F3u;
    if (b == 0xD8u) return 0x05F4u;
    if (b == 0x91u) return 0x2018u;
    if (b == 0x92u) return 0x2019u;
    if (b == 0x93u) return 0x201Cu;
    if (b == 0x94u) return 0x201Du;
    if (b == 0x96u) return 0x2013u;
    if (b == 0x97u) return 0x2014u;
    if (b == 0x85u) return 0x2026u;
    return b;
}

DOC_SEC static void set_part_chapters(epub_book_t *book, uint32_t total_len, uint32_t chunk_sz) {
    uint32_t n = (total_len + chunk_sz - 1u) / chunk_sz;
    if (n == 0) n = 1;
    if (n > EPUB_MAX_CHAPTERS) n = EPUB_MAX_CHAPTERS;
    if (epub_alloc_chapters(book, n) != 0) return;
    uint32_t off = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t sz = (i + 1u == n) ? (total_len - off) : chunk_sz;
        if (off + sz > total_len) sz = total_len - off;
        epub_chapter_t *c = &book->chapters[i];
        k_memset(c, 0, sizeof(*c));
        c->local_off = off;
        c->comp_size = sz;
        c->uncomp_size = sz;
        book->total_uncomp += sz;
        off += sz;
    }
    book->chapter_count = (uint16_t)n;
}

/* copy the heading text that starts at t (after the \x01 marker) as a chapter title */
DOC_SEC static void heading_title(const char *t, const char *end, char *out, uint32_t cap) {
    uint32_t n = 0;
    while (t < end && *t != '\n' && n + 1 < cap) {
        char c = *t++;
        if (c == '\x01') continue;
        out[n++] = c;
    }
    /* stopped by cap inside a UTF-8 sequence: drop its incomplete start (whole letters are kept) */
    while (n > 0 && t < end && ((uint8_t)*t & 0xC0u) == 0x80u) { n--; t--; }
    out[n] = 0;
}

/* Split pre-extracted UTF-8 text into chapters: a new chapter starts at each heading
   (paragraph marked \x01 by the extractors) once the current one has DOC_MIN_PART bytes,
   and at the last '\n' before DOC_CHUNK_RAW otherwise.  Headings become the chapter
   titles, so the table of contents lists the document's own headings. */
DOC_SEC static int index_inmem_text(epub_book_t *book, doc_ctx_t *dc, char *text, uint32_t len) {
    while (len > 0 && (text[len - 1] == '\n' || text[len - 1] == ' ' || text[len - 1] == '\x01')) len--;
    if (len == 0) {
        const char *dash = "\xE2\x80\x94";
        for (int i = 0; dash[i]; i++) text[len++] = dash[i];
    }
    text[len] = 0;
    dc->text = text;
    dc->text_len = len;

    uint32_t heads = 0;
    for (uint32_t i = 0; i + 1 < len; i++) if (text[i] == '\n' && text[i + 1] == '\x01') heads++;
    uint32_t est = (len / DOC_CHUNK_RAW) + heads + 2u;
    if (est > EPUB_MAX_CHAPTERS) est = EPUB_MAX_CHAPTERS;
    if (epub_alloc_chapters(book, est) != 0) return EPUB_ERR_NO_MEM;

    uint32_t off = 0;
    uint16_t ch = 0;
    while (off < len && ch < book->chapter_cap) {
        uint32_t lim = off + DOC_CHUNK_RAW, end = len;
        if (lim < len && ch + 1u < book->chapter_cap) {
            end = 0;
            for (uint32_t q = off + DOC_MIN_PART; q + 1 < lim; q++)
                if (text[q] == '\n' && text[q + 1] == '\x01') { end = q + 1u; break; }
            if (!end) {
                uint32_t back = lim;
                while (back > off + DOC_CHUNK_RAW / 2u && text[back] != '\n') back--;
                if (text[back] == '\n') end = back + 1u;
                else { end = lim; while (end > off + 1u && ((uint8_t)text[end] & 0xC0u) == 0x80u) end--; }
            }
        } else if (lim < len) {
            end = len;                                   /* chapter table full: rest in the last one */
        } else {
            for (uint32_t q = off + DOC_MIN_PART; q + 1 < len; q++)
                if (text[q] == '\n' && text[q + 1] == '\x01') { end = q + 1u; break; }
        }
        epub_chapter_t *c = &book->chapters[ch];
        k_memset(c, 0, sizeof(*c));
        c->local_off = off;
        c->comp_size = end - off;
        c->uncomp_size = end - off;
        if (text[off] == '\x01') heading_title(text + off + 1, text + end, c->title, sizeof(c->title));
        else if (ch > 0 && book->chapters[ch - 1].title[0]) {           /* continuation of a long section */
            k_strlcpy(c->title, book->chapters[ch - 1].title, sizeof(c->title) - 4);
            uint32_t tl = k_strlen(c->title);
            if (tl < 3 || k_strcmp(c->title + tl - 3, "\xE2\x80\xA6") != 0) k_strlcpy(c->title + tl, "\xE2\x80\xA6", 4);
        }
        book->total_uncomp += c->uncomp_size;
        ch++;
        off = end;
    }
    book->chapter_count = ch;
    return EPUB_OK;
}

/* ================================ TXT ================================ */
DOC_SEC static uint8_t detect_txt_enc(const uint8_t *b, uint32_t n, uint8_t *bom) {
    *bom = 0;
    if (n >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF) { *bom = 3; return ENC_UTF8; }
    if (n >= 2 && b[0] == 0xFF && b[1] == 0xFE) { *bom = 2; return ENC_UTF16LE; }
    if (n >= 2 && b[0] == 0xFE && b[1] == 0xFF) { *bom = 2; return ENC_UTF16BE; }

    /* UTF-16 without BOM: the high byte of most code units is 0x00 (Latin) or 0x05 (Hebrew) */
    uint32_t z_odd = 0, z_even = 0, pairs = n / 2u;
    for (uint32_t i = 0; i + 1 < n; i += 2) {
        if ((b[i + 1] == 0 || b[i + 1] == 5) && b[i] != 0 && b[i] != 5) z_odd++;
        if ((b[i] == 0 || b[i] == 5) && b[i + 1] != 0 && b[i + 1] != 5) z_even++;
    }
    if (pairs >= 8 && z_odd * 4u > pairs * 3u) return ENC_UTF16LE;
    if (pairs >= 8 && z_even * 4u > pairs * 3u) return ENC_UTF16BE;

    int utf8_ok = 1, non_ascii = 0;
    for (uint32_t i = 0; i < n; ) {
        uint8_t c = b[i];
        if (c < 0x80u) { i++; continue; }
        non_ascii++;
        uint32_t need = ((c & 0xE0u) == 0xC0u) ? 1u : ((c & 0xF0u) == 0xE0u) ? 2u : ((c & 0xF8u) == 0xF0u) ? 3u : 9u;
        if (need == 9u) { utf8_ok = 0; break; }
        uint32_t k = 1;
        while (k <= need && i + k < n && (b[i + k] & 0xC0u) == 0x80u) k++;
        if (k <= need && i + k < n) { utf8_ok = 0; break; }   /* bad sequence (a cut one at the end of the probe is fine) */
        i += k;
    }
    if (non_ascii && utf8_ok) return ENC_UTF8;
    return non_ascii ? ENC_CP1255 : ENC_UTF8;
}

DOC_SEC static int txt_open(epub_book_t *book, doc_ctx_t *dc, SFS_HANDLE h, uint32_t fsize) {
    uint8_t *probe = (uint8_t *)os_alloc(4096);
    if (!probe) return EPUB_ERR_NO_MEM;
    uint32_t pn = 0;
    if (d_read_at(h, fsize, 0, probe, 4096, &pn) != 0) { os_free(probe); return EPUB_ERR_OPEN; }
    dc->enc = detect_txt_enc(probe, pn, &dc->skip_bom);
    set_part_chapters(book, fsize, DOC_CHUNK_RAW);
    if (book->chapter_count == 0) { os_free(probe); return EPUB_ERR_NO_MEM; }
    /* move every part boundary back to just after a line end, or at least to a character start,
       so no line and no Hebrew (multi-byte) character is split between two parts */
    int u16 = (dc->enc == ENC_UTF16LE || dc->enc == ENC_UTF16BE);
    for (uint16_t i = 1; i < book->chapter_count; i++) {
        uint32_t b = book->chapters[i].local_off & (u16 ? ~1u : ~0u);
        uint32_t prev = book->chapters[i - 1].local_off;
        uint32_t w0 = (b - prev > 1024u) ? b - 1024u : prev + 1u;
        w0 &= u16 ? ~1u : ~0u;
        uint32_t got = 0, nb = b;
        /* window [w0, b] : the bytes before the boundary plus the byte at it (probe[span]) */
        uint32_t span = b - w0;
        if (b > w0 && b < fsize && d_read_at(h, fsize, w0, probe, span + 1u, &got) == 0 && got == span + 1u) {
            uint32_t k = span;
            if (u16) {
                while (k >= 2 && !((dc->enc == ENC_UTF16LE) ? (probe[k - 2] == '\n' && probe[k - 1] == 0) : (probe[k - 2] == 0 && probe[k - 1] == '\n'))) k -= 2;
                if (k >= 2) nb = w0 + k;
            } else {
                while (k > 0 && probe[k - 1] != '\n') k--;
                if (k > 0) nb = w0 + k;
                else if (dc->enc == ENC_UTF8) {          /* no line end nearby: back up to a character start */
                    k = span;
                    while (k > 0 && span - k < 3u && (probe[k] & 0xC0u) == 0x80u) k--;
                    nb = w0 + k;
                }
            }
        }
        if (nb <= prev) nb = b;
        book->chapters[i].local_off = nb;
    }
    os_free(probe);
    for (uint16_t i = 0; i < book->chapter_count; i++) {
        uint32_t e = (i + 1u < book->chapter_count) ? book->chapters[i + 1].local_off : fsize;
        book->chapters[i].comp_size = book->chapters[i].uncomp_size = e - book->chapters[i].local_off;
        book->chapters[i].title[0] = 0;
    }
    return EPUB_OK;
}

DOC_SEC static int txt_load(epub_book_t *book, doc_ctx_t *dc, uint16_t idx) {
    epub_chapter_t *ch = &book->chapters[idx];
    uint32_t off = ch->local_off;
    uint32_t len = ch->comp_size;
    if (idx == 0 && off == 0 && len > dc->skip_bom) { off += dc->skip_bom; len -= dc->skip_bom; }
    if (len > EPUB_MAX_CHAPTER_SZ) { len = EPUB_MAX_CHAPTER_SZ; book->truncated = 1; }
    uint8_t *raw = (uint8_t *)os_alloc(len + 2u);
    if (!raw) return EPUB_ERR_NO_MEM;
    uint32_t got = 0;
    if (d_read_at(book->file_handle, book->file_size, off, raw, len, &got) != 0) {
        os_free(raw); return EPUB_ERR_CHAPTER;
    }
    uint32_t cap = got * 3u + 16u;
    char *dst = (char *)os_alloc(cap);
    if (!dst) { os_free(raw); return EPUB_ERR_NO_MEM; }

    uint32_t out = 0;
    if (dc->enc == ENC_UTF16LE || dc->enc == ENC_UTF16BE) {
        for (uint32_t i = 0; i + 1 < got && out + 4 < cap; i += 2) {
            uint16_t u = (dc->enc == ENC_UTF16LE)
                ? (uint16_t)(raw[i] | ((uint16_t)raw[i + 1] << 8))
                : (uint16_t)(((uint16_t)raw[i] << 8) | raw[i + 1]);
            if (u == '\r') continue;
            if (u == '\t') { dst[out++] = ' '; dst[out++] = ' '; continue; }
            out = d_put_utf8(dst, out, cap, u);
        }
    } else if (dc->enc == ENC_CP1255) {
        for (uint32_t i = 0; i < got && out + 4 < cap; i++) {
            uint8_t c = raw[i];
            if (c == '\r') continue;
            if (c == '\t') { dst[out++] = ' '; dst[out++] = ' '; continue; }
            out = d_put_utf8(dst, out, cap, cp1255_to_u16(c));
        }
    } else {
        for (uint32_t i = 0; i < got && out + 2 < cap; i++) {
            uint8_t c = raw[i];
            if (c == '\r' || c == 0) continue;
            if (c == '\t') { dst[out++] = ' '; dst[out++] = ' '; continue; }
            dst[out++] = (char)c;
        }
    }
    os_free(raw);
    if (out == 0) { dst[out++] = '-'; }
    dst[out] = 0;
    book->clean_utf8 = dst;
    book->clean_len = out;
    book->cur_chapter = idx;
    return EPUB_OK;
}

/* ================================ RTF ================================ */
DOC_SEC static int rtf_is_skip_dest(const char *w, size_t n) {
    static const char *const skips[] = {
        "fonttbl", "colortbl", "stylesheet", "info", "pict", "object",
        "header", "footer", "headerl", "headerr", "headerf",
        "footerl", "footerr", "footerf", "fldinst", "listtable",
        "listoverridetable", "revtbl", "rsidtbl", "generator", "xmlnstbl", "datastore", "themedata"
    };
    for (unsigned i = 0; i < sizeof(skips) / sizeof(skips[0]); i++) {
        size_t sl = k_strlen(skips[i]);
        if (n == sl && k_strncasecmp(w, skips[i], sl) == 0) return 1;
    }
    return 0;
}

DOC_SEC static int rtf_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* RTF 8-bit text: Windows-1255 for Hebrew documents, else Windows-1252 (Latin-1 + quotes/dashes) */
DOC_SEC static uint16_t rtf_byte(uint8_t b, int heb) {
    return (heb || b < 0xA0u) ? cp1255_to_u16(b) : (uint16_t)b;
}

DOC_SEC static int rtf_open(epub_book_t *book, doc_ctx_t *dc, SFS_HANDLE h, uint32_t fsize) {
    uint32_t rsz = fsize > DOC_MAX_INMEM ? DOC_MAX_INMEM : fsize;
    if (rsz < fsize) book->doc_trunc = 1;
    uint8_t *raw = (uint8_t *)os_alloc(rsz + 1u);
    if (!raw) return EPUB_ERR_NO_MEM;
    uint32_t got = 0;
    if (d_read_at(h, fsize, 0, raw, rsz, &got) != 0) { os_free(raw); return EPUB_ERR_OPEN; }
    raw[got] = 0;

    int heb = 1;                         /* \ansicpg1255 (or none): bytes are Windows-1255 */
    uint32_t cap = got + 256u;
    char *dst = (char *)os_alloc(cap);
    if (!dst) { os_free(raw); return EPUB_ERR_NO_MEM; }

    uint8_t uc_stack[32];
    uint8_t skip_lvl[32];
    int depth = 0, skip_depth = 0;
    uc_stack[0] = 1;
    skip_lvl[0] = 0;
    int skip_chars = 0;
    uint32_t out = 0;

    for (uint32_t i = 0; i < got && out + 8 < cap; ) {
        char c = (char)raw[i];
        if (c == '{') {
            if (depth + 1 < 32) {
                depth++;
                uc_stack[depth] = uc_stack[depth - 1];
                skip_lvl[depth] = 0;
            }
            i++; continue;
        }
        if (c == '}') {
            if (skip_depth == depth && skip_lvl[depth]) skip_depth = 0;
            if (depth > 0) depth--;
            skip_chars = 0;
            i++; continue;
        }
        if (c == '\r' || c == '\n') { i++; continue; }
        if (c == '\\') {
            i++;
            if (i >= got) break;
            char nc = (char)raw[i];
            if (nc == '*') {
                if (!skip_depth) { skip_depth = depth; skip_lvl[depth] = 1; }
                i++; continue;
            }
            if (nc == '\'' && i + 2 < got) {
                int h1 = rtf_hex((char)raw[i + 1]), h2 = rtf_hex((char)raw[i + 2]);
                i += 3;
                if (!skip_depth && h1 >= 0 && h2 >= 0) {
                    if (skip_chars > 0) skip_chars--;
                    else out = d_put_utf8(dst, out, cap, rtf_byte((uint8_t)((h1 << 4) | h2), heb));
                }
                continue;
            }
            if (nc == '\\' || nc == '{' || nc == '}') {
                i++;
                if (!skip_depth) {
                    if (skip_chars > 0) skip_chars--;
                    else dst[out++] = nc;
                }
                continue;
            }
            if (nc == '~') { i++; if (!skip_depth) dst[out++] = ' '; continue; }
            if (nc == '-' || nc == '_') { i++; if (!skip_depth) dst[out++] = '-'; continue; }
            /* control word */
            uint32_t ws = i;
            while (i < got && ((raw[i] >= 'a' && raw[i] <= 'z') || (raw[i] >= 'A' && raw[i] <= 'Z'))) i++;
            size_t wlen = i - ws;
            int has_param = 0;
            int32_t param = 0;
            if (i < got && (raw[i] == '-' || (raw[i] >= '0' && raw[i] <= '9'))) {
                has_param = 1;
                int neg = 0;
                if (raw[i] == '-') { neg = 1; i++; }
                while (i < got && raw[i] >= '0' && raw[i] <= '9') { param = param * 10 + (raw[i] - '0'); i++; }
                if (neg) param = -param;
            }
            if (i < got && raw[i] == ' ') i++;

            const char *w = (const char *)(raw + ws);
            if (rtf_is_skip_dest(w, wlen)) {
                if (!skip_depth) { skip_depth = depth; skip_lvl[depth] = 1; }
                continue;
            }
            if (skip_depth) continue;
            if (wlen == 2 && k_strncasecmp(w, "uc", 2) == 0 && has_param) {
                uc_stack[depth] = (uint8_t)(param >= 0 && param <= 10 ? param : 1);
            } else if (wlen == 1 && w[0] == 'u' && has_param) {
                uint32_t cp = (param < 0) ? (uint32_t)(param + 65536) : (uint32_t)param;
                out = d_put_utf8(dst, out, cap, cp);
                skip_chars = uc_stack[depth];
            } else if ((wlen == 3 && k_strncasecmp(w, "par", 3) == 0) ||
                       (wlen == 4 && k_strncasecmp(w, "line", 4) == 0) ||
                       (wlen == 4 && k_strncasecmp(w, "page", 4) == 0)) {
                dst[out++] = '\n';
            } else if (wlen == 3 && k_strncasecmp(w, "tab", 3) == 0) {
                dst[out++] = ' '; dst[out++] = ' ';
            } else if (wlen == 7 && k_strncasecmp(w, "ansicpg", 7) == 0 && has_param) {
                heb = (param == 1255);
            } else if (wlen == 4 && k_strncasecmp(w, "cell", 4) == 0) {
                dst[out++] = ' '; dst[out++] = '|'; dst[out++] = ' ';
            } else if ((wlen == 3 && k_strncasecmp(w, "row", 3) == 0) || (wlen == 4 && k_strncasecmp(w, "sect", 4) == 0)) {
                dst[out++] = '\n';
            } else if (wlen == 6 && k_strncasecmp(w, "bullet", 6) == 0) {
                out = d_put_utf8(dst, out, cap, 0x2022u);
            } else if (wlen == 9 && k_strncasecmp(w, "ldblquote", 9) == 0) {
                out = d_put_utf8(dst, out, cap, 0x201Cu);
            } else if (wlen == 9 && k_strncasecmp(w, "rdblquote", 9) == 0) {
                out = d_put_utf8(dst, out, cap, 0x201Du);
            } else if (wlen == 6 && k_strncasecmp(w, "emdash", 6) == 0) {
                out = d_put_utf8(dst, out, cap, 0x2014u);
            } else if (wlen == 6 && k_strncasecmp(w, "endash", 6) == 0) {
                out = d_put_utf8(dst, out, cap, 0x2013u);
            }
            continue;
        }
        i++;
        if (skip_depth) continue;
        if (skip_chars > 0) { skip_chars--; continue; }
        out = d_put_utf8(dst, out, cap, rtf_byte((uint8_t)c, heb));
    }
    os_free(raw);
    return index_inmem_text(book, dc, dst, out);
}

/* ================================ DOCX ================================ */
DOC_SEC static int docx_open(epub_book_t *book, doc_ctx_t *dc, SFS_HANDLE h, uint32_t fsize) {
    uint32_t cd_off = 0, cd_sz = 0;
    if (epub_find_eocd(h, fsize, &cd_off, &cd_sz) != 0) return EPUB_ERR_NOT_ZIP;
    uint8_t *cd = (uint8_t *)os_alloc(cd_sz);
    if (!cd) return EPUB_ERR_NO_MEM;
    if (d_read_at(h, fsize, cd_off, cd, cd_sz, NULL) != 0) { os_free(cd); return EPUB_ERR_NOT_ZIP; }

    uint32_t loff = 0, csz = 0, usz = 0;
    uint16_t meth = 0;
    int found = epub_zip_find(cd, cd_sz, "word/document.xml", &loff, &csz, &usz, &meth);
    os_free(cd);
    if (found != 0) return EPUB_ERR_NO_CONTENT;

    uint32_t xlen = 0;
    uint8_t trunc = 0;
    /* large documents: up to 1 MB of XML; if the heap cannot give that much, 384 KB */
    uint8_t *xml = epub_zip_extract(h, fsize, loff, csz, usz, meth, DOC_MAX_XML, &xlen, &trunc);
    if (!xml && usz > DOC_MAX_INMEM) xml = epub_zip_extract(h, fsize, loff, csz, usz, meth, DOC_MAX_INMEM, &xlen, &trunc);
    if (!xml) return EPUB_ERR_NO_MEM;
    if (trunc) book->doc_trunc = 1;

    /* the text is written over the XML it comes from: every tag/entity is at least as long as
       what it produces, so the write position never passes the read position */
    uint32_t cap = xlen + 1u;
    char *dst = (char *)xml;

    const char *p = (const char *)xml;
    const char *end = p + xlen;
    uint32_t out = 0;
    int in_t = 0, is_head = 0, p_has_text = 0, in_tc = 0, need_pipe = 0;

    while (p < end && out + 16 < cap) {
        if (*p == '<') {
            const char *ts = p + 1, *gt = ts;
            while (gt < end && *gt != '>') gt++;
            if (gt >= end) break;
            int closing = (*ts == '/');
            if (closing) ts++;
            int self_close = (gt > ts && gt[-1] == '/');
            const char *tn = ts;
            while (ts < gt && *ts != ' ' && *ts != '\t' && *ts != '\r' && *ts != '\n' && *ts != '/') ts++;
            size_t tl = (size_t)(ts - tn);

            if (tl == 3 && k_strncasecmp(tn, "w:t", 3) == 0) {
                in_t = (!closing && !self_close) ? 1 : 0;
            } else if (tl == 3 && k_strncasecmp(tn, "w:p", 3) == 0) {
                if (!closing && !self_close) {
                    is_head = 0; p_has_text = 0;
                    if (need_pipe && in_tc) { dst[out++] = ' '; dst[out++] = '|'; dst[out++] = ' '; need_pipe = 0; }
                } else if (closing) {
                    if (p_has_text) { dst[out++] = '\n'; p_has_text = 0; }
                    is_head = 0;
                }
            } else if (!closing && tl == 8 && k_strncasecmp(tn, "w:pStyle", 8) == 0) {
                char val[32];
                if (epub_xml_get_attr(tn, gt, "w:val", val, sizeof(val)) == 0) {      /* 0 = found */
                    if (k_stristr(val, "Heading") || k_stristr(val, "Title") || k_stristr(val, "Subtitle")) is_head = 1;
                }
            } else if (!closing && tl == 7 && k_strncasecmp(tn, "w:numPr", 7) == 0) {
                if (!p_has_text && out + 4 < cap) { dst[out++] = '\xE2'; dst[out++] = '\x80'; dst[out++] = '\xA2'; dst[out++] = ' '; p_has_text = 1; }
            } else if (tl == 4 && k_strncasecmp(tn, "w:tc", 4) == 0) {
                if (!closing) in_tc = 1;
                else { in_tc = 0; need_pipe = 1; }
            } else if (tl == 4 && k_strncasecmp(tn, "w:tr", 4) == 0) {
                if (!closing) need_pipe = 0;
                else { if (out > 0 && dst[out - 1] != '\n') dst[out++] = '\n'; need_pipe = 0; }
            } else if (!closing && tl == 5 && k_strncasecmp(tn, "w:tab", 5) == 0) {
                dst[out++] = ' '; dst[out++] = ' ';
            } else if (!closing && tl == 4 && k_strncasecmp(tn, "w:br", 4) == 0) {
                dst[out++] = '\n';
            }
            p = gt + 1;
            continue;
        }
        if (!in_t) { p++; continue; }
        if (is_head && !p_has_text) dst[out++] = '\x01';
        if (*p == '&') {
            p++;
            char eb[8];
            int el = epub_decode_entity(&p, end, eb);
            for (int k = 0; k < el && out + 1 < cap; k++) dst[out++] = eb[k];
            if (el > 0) p_has_text = 1;
        } else {
            char c = *p++;
            if (c != '\r' && c != '\n') { dst[out++] = c; p_has_text = 1; }
        }
    }
    /* keep only the text: copy it into a buffer of its own size and drop the XML buffer */
    char *txt = (char *)os_alloc(out + 4u);
    if (txt) { k_memcpy(txt, dst, out); os_free(xml); dst = txt; }
    return index_inmem_text(book, dc, dst, out);
}

/* ================================ DOC (OLE2) ================================ */
DOC_SEC static uint8_t *ole_read_stream(SFS_HANDLE h, uint32_t fsize, const uint32_t *fat, uint32_t nfat,
                                        uint32_t sec_sz, uint32_t start_sec, uint32_t stream_sz, uint32_t max_sz) {
    uint32_t want = stream_sz < max_sz ? stream_sz : max_sz;
    uint8_t *buf = (uint8_t *)os_alloc(want + sec_sz);
    if (!buf) return NULL;
    uint32_t pos = 0, sec = start_sec, steps = 0;
    while (pos < want && sec < 0xFFFFFFFAu && steps < 4096u) {
        uint32_t foff = 512u + sec * sec_sz;
        uint32_t got = 0;
        if (d_read_at(h, fsize, foff, buf + pos, sec_sz, &got) != 0 || got == 0) break;
        pos += got;
        sec = (sec < nfat) ? fat[sec] : 0xFFFFFFFEu;
        steps++;
    }
    return buf;
}

DOC_SEC static int ole_name_eq(const uint8_t *ent, const char *ascii) {
    uint16_t nbytes = d_rd16(ent + 0x40);
    size_t al = k_strlen(ascii);
    if (nbytes != (al + 1u) * 2u) return 0;
    for (size_t i = 0; i < al; i++) {
        uint16_t c = d_rd16(ent + i * 2u);
        char a = ascii[i];
        if (c >= 'A' && c <= 'Z') c += 32;
        if (a >= 'A' && a <= 'Z') a += 32;
        if (c != (uint8_t)a) return 0;
    }
    return 1;
}

DOC_SEC static int doc_ole_open(epub_book_t *book, doc_ctx_t *dc, SFS_HANDLE h, uint32_t fsize) {
    uint8_t hdr[512];
    if (fsize < 512 || d_read_at(h, fsize, 0, hdr, 512, NULL) != 0) return EPUB_ERR_NOT_ZIP;
    uint16_t sshift = d_rd16(hdr + 0x1E);
    uint32_t sec_sz = (sshift >= 7 && sshift <= 12) ? (1u << sshift) : 512u;
    uint32_t dir_sec = d_rd32(hdr + 0x30);

    uint32_t fat_secs = d_rd32(hdr + 0x2C);
    if (fat_secs > 109u) fat_secs = 109u;
    uint32_t per_sec = sec_sz / 4u;
    uint32_t nfat = fat_secs * per_sec;
    if (nfat > DOC_MAX_FAT) nfat = DOC_MAX_FAT;
    uint32_t *fat = (uint32_t *)os_alloc(nfat * 4u);
    uint8_t *secbuf = (uint8_t *)os_alloc(sec_sz);
    if (!fat || !secbuf) { os_free(fat); os_free(secbuf); return EPUB_ERR_NO_MEM; }

    for (uint32_t i = 0; i < fat_secs; i++) {
        uint32_t fs = d_rd32(hdr + 0x4C + i * 4u);
        if (fs >= 0xFFFFFFFAu) break;
        if (d_read_at(h, fsize, 512u + fs * sec_sz, secbuf, sec_sz, NULL) == 0) {
            for (uint32_t j = 0; j < per_sec && i * per_sec + j < nfat; j++) {
                fat[i * per_sec + j] = d_rd32(secbuf + j * 4u);
            }
        }
    }

    uint32_t wd_sec = 0xFFFFFFFFu, wd_sz = 0;
    uint32_t t0_sec = 0xFFFFFFFFu, t0_sz = 0;
    uint32_t t1_sec = 0xFFFFFFFFu, t1_sz = 0;
    uint32_t ds = dir_sec, steps = 0;
    while (ds < 0xFFFFFFFAu && steps < 128u) {
        if (d_read_at(h, fsize, 512u + ds * sec_sz, secbuf, sec_sz, NULL) != 0) break;
        for (uint32_t off = 0; off + 128u <= sec_sz; off += 128u) {
            const uint8_t *e = secbuf + off;
            if (e[0x42] != 2u) continue; /* stream */
            if (ole_name_eq(e, "WordDocument")) { wd_sec = d_rd32(e + 0x74); wd_sz = d_rd32(e + 0x78); }
            else if (ole_name_eq(e, "1Table")) { t1_sec = d_rd32(e + 0x74); t1_sz = d_rd32(e + 0x78); }
            else if (ole_name_eq(e, "0Table")) { t0_sec = d_rd32(e + 0x74); t0_sz = d_rd32(e + 0x78); }
        }
        ds = (ds < nfat) ? fat[ds] : 0xFFFFFFFEu;
        steps++;
    }
    os_free(secbuf);
    if (wd_sec >= 0xFFFFFFFAu || wd_sz < 512u) { os_free(fat); return EPUB_ERR_NO_CONTENT; }

    uint8_t *wd = ole_read_stream(h, fsize, fat, nfat, sec_sz, wd_sec, wd_sz, DOC_MAX_INMEM);
    if (!wd) { os_free(fat); return EPUB_ERR_NO_MEM; }
    if (wd_sz > DOC_MAX_INMEM) book->doc_trunc = 1;
    uint32_t wd_len = wd_sz < DOC_MAX_INMEM ? wd_sz : DOC_MAX_INMEM;

    uint16_t flags = d_rd16(wd + 0x0A);
    uint32_t ts = (flags & 0x0200u) ? t1_sec : t0_sec;
    uint32_t tsz = (flags & 0x0200u) ? t1_sz : t0_sz;
    uint32_t fc_clx = wd_len > 0x1AAu ? d_rd32(wd + 0x1A2) : 0;
    uint32_t lcb_clx = wd_len > 0x1AAu ? d_rd32(wd + 0x1A6) : 0;

    uint32_t cap = wd_len + 256u;
    char *dst = (char *)os_alloc(cap);
    if (!dst) { os_free(wd); os_free(fat); return EPUB_ERR_NO_MEM; }
    uint32_t out = 0;

    if (ts < 0xFFFFFFFAu && lcb_clx > 8u && fc_clx + lcb_clx <= tsz && tsz <= DOC_MAX_INMEM) {
        uint8_t *tbl = ole_read_stream(h, fsize, fat, nfat, sec_sz, ts, tsz, DOC_MAX_INMEM);
        if (tbl) {
            uint32_t p = fc_clx, pend = fc_clx + lcb_clx;
            while (p < pend && tbl[p] == 1u) {
                if (p + 3u > pend) break;
                uint16_t cb = d_rd16(tbl + p + 1u);
                p += 3u + cb;
            }
            if (p + 5u <= pend && tbl[p] == 2u) {
                uint32_t lcb = d_rd32(tbl + p + 1u);
                p += 5u;
                if (lcb >= 4u && p + lcb <= pend) {
                    uint32_t n = (lcb - 4u) / 12u;
                    const uint8_t *acp = tbl + p;
                    const uint8_t *pcd = tbl + p + (n + 1u) * 4u;
                    int in_field = 0;
                    for (uint32_t i = 0; i < n && out + 8u < cap; i++) {
                        uint32_t c0 = d_rd32(acp + i * 4u);
                        uint32_t c1 = d_rd32(acp + (i + 1u) * 4u);
                        if (c1 <= c0) continue;
                        uint32_t cc = c1 - c0;
                        uint32_t fc = d_rd32(pcd + i * 8u + 2u);
                        int comp = (fc & 0x40000000u) ? 1 : 0;
                        uint32_t boff = comp ? ((fc & ~0x40000000u) >> 1) : fc;
                        uint32_t step = comp ? 1u : 2u;
                        for (uint32_t k = 0; k < cc && boff + step <= wd_len && out + 6u < cap; k++, boff += step) {
                            uint16_t ch = comp ? cp1255_to_u16(wd[boff]) : d_rd16(wd + boff);
                            if (ch == 0x13u) { in_field++; continue; }
                            if (ch == 0x14u) { if (in_field > 0) in_field--; continue; }
                            if (ch == 0x15u) { if (in_field > 0) in_field--; continue; }
                            if (in_field) continue;
                            if (ch == '\r' || ch == 0x0Bu || ch == 0x0Cu) { dst[out++] = '\n'; continue; }
                            if (ch == 0x07u) { dst[out++] = ' '; dst[out++] = '|'; dst[out++] = ' '; continue; }
                            if (ch == '\t') { dst[out++] = ' '; dst[out++] = ' '; continue; }
                            if (ch < 0x20u) continue;
                            out = d_put_utf8(dst, out, cap, ch);
                        }
                    }
                }
            }
            os_free(tbl);
        }
    }
    os_free(fat);

    /* Fallback if piece table was absent/unreadable: scan WordDocument for text */
    if (out == 0) {
        uint32_t start = wd_len > 2048u ? 2048u : 0u;
        for (uint32_t i = start; i + 1 < wd_len && out + 6 < cap; i++) {
            uint8_t c = wd[i];
            if (c == '\r') dst[out++] = '\n';
            else if (c >= 0x20u && c < 0x7Fu) dst[out++] = (char)c;
        }
    }
    os_free(wd);
    return index_inmem_text(book, dc, dst, out);
}

/* ================================ HTML / FB2 ================================ */
DOC_SEC static int html_open(epub_book_t *book, doc_ctx_t *dc, SFS_HANDLE h, uint32_t fsize) {
    uint32_t rsz = fsize > DOC_MAX_INMEM ? DOC_MAX_INMEM : fsize;
    if (rsz < fsize) book->doc_trunc = 1;
    uint8_t *raw = (uint8_t *)os_alloc(rsz + 1u);
    if (!raw) return EPUB_ERR_NO_MEM;
    uint32_t got = 0;
    if (d_read_at(h, fsize, 0, raw, rsz, &got) != 0) { os_free(raw); return EPUB_ERR_OPEN; }
    raw[got] = 0;
    /* pages saved as Windows-1255 (charset=windows-1255 / iso-8859-8, or simply not UTF-8):
       convert to UTF-8 first (markup is ASCII, so the parser is unaffected) */
    uint8_t bom = 0;
    if (detect_txt_enc(raw, got, &bom) == ENC_CP1255) {
        uint8_t *u8 = (uint8_t *)os_alloc(got * 3u + 1u);
        if (u8) {
            uint32_t o = 0;
            for (uint32_t i = 0; i < got; i++) o = d_put_utf8((char *)u8, o, got * 3u + 1u, cp1255_to_u16(raw[i]));
            u8[o] = 0;
            os_free(raw); raw = u8; got = o;
        }
    }
    uint32_t cap = got + got / 4u + 128u;
    char *dst = (char *)os_alloc(cap);
    if (!dst) { os_free(raw); return EPUB_ERR_NO_MEM; }
    uint32_t out = epub_html_to_utf8(raw, got, dst, cap);
    os_free(raw);
    return index_inmem_text(book, dc, dst, out);
}

/* ================================ DISPATCH ================================ */
DOC_SEC int doc_open(epub_book_t *book, uint8_t fmt, SFS_HANDLE h, uint32_t fsize, epub_stage_fn cb, void *ctx) {
    (void)cb; (void)ctx;
    doc_ctx_t *dc = (doc_ctx_t *)os_alloc(sizeof(doc_ctx_t));
    if (!dc) return EPUB_ERR_NO_MEM;
    k_memset(dc, 0, sizeof(*dc));
    book->doc_ctx = dc;
    book->fmt = fmt;

    int rc = EPUB_ERR_NO_CONTENT;
    if (fmt == DOC_FMT_TXT) rc = txt_open(book, dc, h, fsize);
    else if (fmt == DOC_FMT_RTF) rc = rtf_open(book, dc, h, fsize);
    else if (fmt == DOC_FMT_DOCX) rc = docx_open(book, dc, h, fsize);
    else if (fmt == DOC_FMT_DOC) rc = doc_ole_open(book, dc, h, fsize);
    else if (fmt == DOC_FMT_HTML) rc = html_open(book, dc, h, fsize);

    if (rc != EPUB_OK) { doc_close(book); return rc; }
    return EPUB_OK;
}

DOC_SEC int doc_load_chapter(epub_book_t *book, uint16_t idx) {
    doc_ctx_t *dc = (doc_ctx_t *)book->doc_ctx;
    if (!dc || idx >= book->chapter_count) return EPUB_ERR_CHAPTER;
    if (book->clean_utf8) { os_free(book->clean_utf8); book->clean_utf8 = NULL; }
    book->clean_len = 0;
    book->line_count = 0;
    book->truncated = 0;

    if (book->fmt == DOC_FMT_TXT) return txt_load(book, dc, idx);

    epub_chapter_t *ch = &book->chapters[idx];
    uint32_t off = ch->local_off;
    uint32_t len = ch->uncomp_size;
    if (!dc->text || off >= dc->text_len) return EPUB_ERR_CHAPTER;
    if (off + len > dc->text_len) len = dc->text_len - off;
    if (len > EPUB_MAX_CHAPTER_SZ) { len = EPUB_MAX_CHAPTER_SZ; book->truncated = 1; }
    char *dst = (char *)os_alloc(len + 2u);
    if (!dst) return EPUB_ERR_NO_MEM;
    k_memcpy(dst, dc->text + off, len);
    dst[len] = 0;
    book->clean_utf8 = dst;
    book->clean_len = len;
    book->cur_chapter = idx;
    return EPUB_OK;
}

DOC_SEC void doc_close(epub_book_t *book) {
    doc_ctx_t *dc = (doc_ctx_t *)book->doc_ctx;
    if (!dc) return;
    if (dc->text) { os_free(dc->text); dc->text = NULL; }
    os_free(dc);
    book->doc_ctx = NULL;
}
