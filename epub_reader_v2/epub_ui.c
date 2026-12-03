/* File Reader (EPUB, PDF, DOCX, DOC, RTF, TXT, HTML/FB2) — UI, file browser, persistence.
 * Design rules (MOCOR, keypad phone, 240x320):
 *  - key handlers only change state and post MSG_FULL_PAINT (MMK_PostMsg); all heavy work
 *    (directory scan, book open, chapter load, repagination) runs from the paint handler
 *    behind a "loading" screen, at a shallow stack depth
 *  - all large buffers live in the heap context; no static mutable data
 *  - every file record is CRC-checked and written to alternating A/B slots
 */
#include "mocor_api.h"
#include "epub.h"
#include "util.h"
#include "inflate.h"
#include "img_dec.h"
#include "fonts_blob.h"

#define APP_WIN_ID   0x00330077u
#define APP_MAGIC    0x32555045u   /* "EPU2" */
#define LCD_W        240
#define LCD_H        320
#define STATUS_H     18
#define BAR_H        26
#define SK_H         24
#define ROW_H        26

#define SET_MAGIC    0x53425045u   /* "EPBS" */
#define BOOK_MAGIC   0x4B425045u   /* "EPBK" */
#define MAX_BM       20
#define MAX_RECENT   4
#define PATH_STORE   160
#define MAX_FILES    200
#define POOL_WCHARS  6000
#define NAME_MAX_W   120

typedef struct {
    uint8_t font_px;   /* 12..30 */
    uint8_t spacing;   /* 0..3 */
    uint8_t margin;    /* 0..3 */
    uint8_t align;     /* 0 auto, 1 right, 2 left, 3 center */
    uint8_t theme;     /* 0 paper, 1 white, 2 sepia, 3 night */
    uint8_t scroll;    /* 0..3 : 1,2,3 lines, half page */
    uint8_t nikud;     /* bit0: show vowels; bits1-3: typeface (TF_*) */
    uint8_t status;    /* 0 full, 1 minimal, 2 hidden */
} view_t;

typedef struct {
    uint32_t magic, seq;
    view_t   view;
    uint8_t  keep_awake, opening, show_all, open_stage;   /* open_stage: last step reached while opening (crash diagnosis) */
    uint16_t last_book[PATH_STORE];
    uint16_t last_dir[PATH_STORE];
    uint16_t recent[MAX_RECENT][PATH_STORE];
    uint32_t crc;
} settings_t;

typedef struct {
    uint16_t chapter;
    uint8_t  pct;
    uint8_t  pad;
    uint32_t off;
    char     label[40];
} bmark_t;

typedef struct {
    uint32_t magic, seq, path_hash;
    uint16_t chapter, bm_count;
    uint32_t off;
    view_t   view;
    uint8_t  has_view, pct, pad[2];
    bmark_t  bm[MAX_BM];
    uint32_t crc;
} bookrec_t;

typedef struct {
    uint16_t name_off, name_len;
    uint8_t  is_dir, is_epub, pad[2];
    uint32_t size;
} fentry_t;

enum { SC_HOME, SC_BROWSER, SC_READER, SC_MENU, SC_TOC, SC_BOOKMARKS, SC_SETTINGS, SC_HELP, SC_MSG, SC_CONFIRM, SC_GOTO, SC_SEARCH };
enum { JOB_NONE, JOB_SCAN, JOB_OPEN, JOB_CHAPTER, JOB_REPAG, JOB_SEARCH };

typedef struct {
    uint32_t     magic;
    MMI_WIN_ID_T win;
    int          is_heb;
    uint8_t      screen, back_screen, job, paint_pending;
    uint8_t      keys_since_post, book_open, dirty, closing;

    void        *fb;
    uint32_t     stride, lw, lh, bpp32;

    settings_t   set;
    bookrec_t    rec;
    view_t       view;          /* active view */
    epub_book_t  book;
    uint16_t     book_path[260];

    uint32_t     top_line, lpp, line_h;
    int          text_x, text_w, text_y, text_h;
    uint16_t     moves;         /* page moves since last save */

    /* pending chapter job */
    uint16_t     pend_ch;
    uint8_t      pend_mode;     /* 0 offset, 1 end, 2 fraction */
    uint32_t     pend_val;

    /* list */
    int          sel, scroll;

    /* browser */
    uint16_t     cur_dir[260];
    int          at_drives;
    fentry_t    *fe;
    uint16_t    *pool;
    uint32_t     pool_used;
    int          fcount;
    uint8_t      scan_failed;

    /* misc */
    int          goto_pct;
    int          err;
    char         toast[64];
    char         msg_title[64];
    char         msg_text[200];

    /* scratch (kept here, not on the stack) */
    uint16_t     wdraw[208];
    uint16_t     wline[260];
    uint16_t     wpath[300];
    char         u8a[200];
    char         u8b[64];
    char         row_l[200];
    char         row_v[48];
    uint16_t     pagebuf[256];
    uint16_t     req_path[260]; /* book requested by the user; book_path = book currently open */
    uint8_t      fmt_filter;
    uint8_t      search_mode, search_key, search_tap;
    uint32_t     search_tick;
    char         search_u8[64];
    uint16_t     search_w[32];
    uint8_t      search_wlen;
    /* last search hit (so "find next" moves on) */
    uint8_t          srch_valid, set_dirty;
    uint16_t         srch_ch;
    uint32_t         srch_off;
    /* bitmap typeface cache: one face+size inflated at a time */
    /* scanned PDF page shown as a picture */
    uint8_t         *pimg;
    uint32_t         pimg_w, pimg_h;
    int32_t          pimg_x, pimg_y;
    uint8_t          pimg_on, pimg_zoom;
    uint8_t         *fraw;
    int8_t           fface;
    uint8_t          fsi;
    int16_t          clip_t, clip_b;  /* vertical clip for bitmap text */
} app_t;

#define T(h, e) (a->is_heb ? (h) : (e))

/* ===================== small helpers ===================== */

static uint32_t crc32_fnv(const void *p, uint32_t n) {
    const uint8_t *b = (const uint8_t *)p;
    uint32_t h = 0x811C9DC5u;
    while (n--) { h ^= *b++; h *= 0x01000193u; }
    return h;
}

static uint32_t wpath_hash(const uint16_t *w) {
    uint32_t h = 0x811C9DC5u;
    for (; *w; w++) {
        uint16_t c = *w;
        if (c >= 'A' && c <= 'Z') c = (uint16_t)(c + 32);
        if (c == '/') c = '\\';
        h ^= (uint8_t)c; h *= 0x01000193u;
        h ^= (uint8_t)(c >> 8); h *= 0x01000193u;
    }
    return h;
}

static void u32_to_dec(uint32_t v, char *out) { k_u32_to_str(v, out); }

static void str_append(char *dst, size_t cap, const char *s) {
    size_t l = k_strlen(dst);
    if (l < cap) k_strlcpy(dst + l, s, cap - l);
}

static void str_append_num(char *dst, size_t cap, uint32_t v) {
    char nb[12];
    u32_to_dec(v, nb);
    str_append(dst, cap, nb);
}

static void wstr_append_ascii(uint16_t *dst, size_t cap, const char *s) {
    size_t l = k_wstrlen(dst);
    while (*s && l + 1 < cap) dst[l++] = (uint8_t)*s++;
    dst[l] = 0;
}

static int wstr_eq_ci(const uint16_t *x, const uint16_t *y) {
    for (;; x++, y++) {
        uint16_t c1 = *x, c2 = *y;
        if (c1 >= 'A' && c1 <= 'Z') c1 = (uint16_t)(c1 + 32);
        if (c2 >= 'A' && c2 <= 'Z') c2 = (uint16_t)(c2 + 32);
        if (c1 != c2) return 0;
        if (!c1) return 1;
    }
}

static const uint16_t *wbasename(const uint16_t *p) {
    const uint16_t *b = p;
    for (; *p; p++) if (*p == '\\' || *p == '/') b = p + 1;
    return b;
}

/* ===================== themes ===================== */

typedef struct { uint16_t bg, fg, head, bar, bar_fg, accent, sel_fg, dim; } theme_t;
static const theme_t THEMES[4] = {
    /* paper  */ { 0xF77B, 0x2945, 0x8A43, 0xE6D9, 0x4208, 0x9A44, 0xFFFF, 0x8C51 },
    /* white  */ { 0xFFFF, 0x0000, 0x02B9, 0xE71C, 0x2104, 0x02B9, 0xFFFF, 0x8410 },
    /* sepia  */ { 0xF718, 0x3122, 0x7261, 0xDE11, 0x3122, 0x7261, 0xFFFF, 0x8C0C },
    /* night  */ { 0x0841, 0xBDF7, 0xEC40, 0x2104, 0x9CD3, 0xC440, 0x0000, 0x6B4D },
};
static const theme_t *TH(const app_t *a) { return &THEMES[a->view.theme & 3]; }

static const uint8_t FONT_SIZES[] = { 12, 14, 16, 18, 20, 22, 24, 26, 28, 30 };
static const uint8_t SPACING_PX[4] = { 2, 5, 9, 14 };
static const uint8_t MARGIN_PX[4]  = { 3, 8, 14, 20 };

static void view_defaults(view_t *v) {
    v->font_px = 18; v->spacing = 1; v->margin = 1; v->align = 0;
    v->theme = 0; v->scroll = 1; v->nikud = 1; v->status = 0;
}

#define TF_COUNT 3   /* 0 firmware font, 1 Frank Ruehl, 2 Frank Ruehl bold */
static int tf_of(const view_t *v) { int t = (v->nikud >> 1) & 7; return t < TF_COUNT ? t : 0; }

static void view_sanitize(view_t *v) {
    int ok = 0;
    for (unsigned i = 0; i < sizeof(FONT_SIZES); i++) if (v->font_px == FONT_SIZES[i]) ok = 1;
    if (!ok) v->font_px = 18;
    if (((v->nikud >> 1) & 7) && ((v->nikud >> 1) & 7) < TF_COUNT) {   /* embedded typeface: 14..26 px */
        if (v->font_px < 14) v->font_px = 14;
        if (v->font_px > 26) v->font_px = 26;
    }
    if (v->spacing > 3) v->spacing = 1;
    if (v->margin > 3) v->margin = 1;
    if (v->align > 3) v->align = 0;
    if (v->theme > 3) v->theme = 0;
    if (v->scroll > 3) v->scroll = 1;
    if ((v->nikud & ~0x0Fu) || ((v->nikud >> 1) & 7) >= TF_COUNT) v->nikud = (uint8_t)(v->nikud & 1);
    if (v->status > 2) v->status = 0;
}

/* ===================== LCD ===================== */

static int lcd_acquire(app_t *a) {
    uint32_t s = 0, w = 0, h = 0;
    void *fb = NULL;
    if (!FN_GUILCD_GetLayerInfo(LCD_DEV_MAIN, &s, &w, &h, &fb) || !fb || w < LCD_W || h < LCD_H || s < w) return 0;
    uint32_t fmt = FN_GUILCD_GetPixelFormat(LCD_DEV_MAIN);
    a->fb = fb; a->stride = s; a->lw = w; a->lh = h;
    a->bpp32 = (fmt == 0 || fmt == 9) ? 1 : 0;
    return 1;
}

static void fill(app_t *a, int x, int y, int w, int h, uint16_t c) {
    if (!a->fb) return;
    if (x < 0) { w += x; x = 0; }
    if (y < STATUS_H) { h -= (STATUS_H - y); y = STATUS_H; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > LCD_H) h = LCD_H - y;
    if (w <= 0 || h <= 0) return;
    if (a->bpp32) {
        uint32_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
        uint32_t c32 = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
        for (int yy = y; yy < y + h; yy++) {
            uint32_t *row = (uint32_t *)a->fb + (uint32_t)yy * a->stride + x;
            for (int xx = 0; xx < w; xx++) row[xx] = c32;
        }
    } else {
        for (int yy = y; yy < y + h; yy++) {
            uint16_t *row = (uint16_t *)a->fb + (uint32_t)yy * a->stride + x;
            for (int xx = 0; xx < w; xx++) row[xx] = c;
        }
    }
}

static void flush(void) {
    GUI_RECT_T r = { 0, STATUS_H, LCD_W - 1, LCD_H - 1 };
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, r);
}

static void txt_w(int x, int y, int w, int h, const uint16_t *ws, uint16_t len, uint16_t color, uint32_t font, uint32_t align) {
    if (!ws || !len || w <= 0 || h <= 0) return;
    if (y < STATUS_H) { h -= (STATUS_H - y); y = STATUS_H; }
    if (h <= 0) return;
    GUI_RECT_T r;
    r.left = (int16_t)x; r.top = (int16_t)y; r.right = (int16_t)(x + w - 1); r.bottom = (int16_t)(y + h - 1);
    MMI_STRING_T ms;
    ms.wstr_ptr = (uint16_t *)ws; ms.wstr_len = len; ms.is_ucs2 = 0;
    GUISTR_STYLE_T st;
    k_memset(&st, 0, sizeof(st));
    FN_GUISTR_STYLE_Init(&st, align, font, color);
    FN_GUISTR_DrawTextInRect(LCD_DEV_MAIN, &r, &r, &ms, &st, GUISTR_STATE_STD, -1);
}

static void txt(app_t *a, int x, int y, int w, int h, const char *u8, uint16_t color, uint32_t font, uint32_t align) {
    uint16_t n = (uint16_t)k_utf8_to_wstr(a->wdraw, 200, u8, k_strlen(u8), 0);
    txt_w(x, y, w, h, a->wdraw, n, color, font, align);
}

static uint32_t ui_align(const app_t *a) { return a->is_heb ? ALIGN_RIGHT_VMID : ALIGN_LEFT_VMID; }

static uint16_t blend16(uint16_t fg, uint16_t bg, uint8_t q) {
    if (q == 3) return fg;
    if (q == 0) return bg;
    uint32_t fr = (fg >> 11) & 0x1F, fgg = (fg >> 5) & 0x3F, fb = fg & 0x1F;
    uint32_t br = (bg >> 11) & 0x1F, bgg = (bg >> 5) & 0x3F, bb = bg & 0x1F;
    uint32_t w = q; /* 1 or 2 out of 3 */
    uint32_t r = (fr * w + br * (3 - w)) / 3;
    uint32_t g = (fgg * w + bgg * (3 - w)) / 3;
    uint32_t b = (fb * w + bb * (3 - w)) / 3;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static uint32_t c16_to_32(uint16_t c) {
    uint32_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
    return 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
}

/* ===================== bitmap typefaces (fonts_blob.h) =====================
   Two embedded faces (Frank Ruehl serif, Sans), 10 sizes each, deflate-compressed; the face/size in
   use is inflated into one heap buffer (a->fraw).  Glyph record (8 bytes): w, h, xoff, yoff (from the
   line top), adv, flags (1 mark, 2 mark on the right, 4 mark on the left), bitmap offset (16 bit).
   Text measurement for pagination uses exactly the same advances as drawing, so lines never run
   past the margins. */
static int tf_face(int tf) { (void)tf; return 0; }
static int tf_bold(int tf) { return tf == 2; }

static int fnt_idx(uint16_t cp) {
    int lo = 0, hi = FONT_NG - 1;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint16_t v = font_cps[mid];
        if (v == cp) return mid;
        if (v < cp) lo = mid + 1; else hi = mid - 1;
    }
    return -1;
}

/* characters a bitmap face may leave out: cantillation, meteg/rafe/upper-lower dots, bidi and
   zero-width controls, soft hyphen */
static int fnt_skip(uint16_t c) {
    return (c >= 0x0591 && c <= 0x05AF) || c == 0x05BD || c == 0x05BF || c == 0x05C4 || c == 0x05C5 ||
           (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || c == 0xFEFF || c == 0x00AD;
}
static uint16_t fnt_map(uint16_t c) { return (c == 0x00A0 || c == 0x2002 || c == 0x2003 || c == 0x2009) ? (uint16_t)' ' : c; }

/* 1 if the embedded faces can draw every character (else the line uses the firmware font) */
static int fnt_covers(const uint16_t *ws, uint16_t n) {
    for (uint16_t i = 0; i < n; i++) {
        uint16_t c = fnt_map(ws[i]);
        if (fnt_idx(c) < 0 && !fnt_skip(c)) return 0;
    }
    return 1;
}

static const uint8_t *fnt_get(app_t *a, int face, uint8_t px) {
    int si = 0, bd = 999;
    for (int i = 0; i < FONT_NSIZES; i++) {
        int d = (int)font_blobs[face * FONT_NSIZES + i].px - (int)px;
        if (d < 0) d = -d;
        if (d < bd) { bd = d; si = i; }
    }
    if (a->fraw && a->fface == face && a->fsi == si) return a->fraw;
    if (!a->fraw) { a->fraw = (uint8_t *)os_alloc(FONT_MAX_RAW + 16); if (!a->fraw) return NULL; }
    const font_blob_t *b = &font_blobs[face * FONT_NSIZES + si];
    uint32_t got = 0;
    a->fface = -1;
    if (raw_inflate(b->z, b->zlen, a->fraw, FONT_MAX_RAW + 16, &got) != 0 || got != b->rawlen) return NULL;
    a->fface = (int8_t)face; a->fsi = (uint8_t)si;
    return a->fraw;
}

static int fnt_adv(const uint8_t *raw, uint16_t c, int bold) {
    int i = fnt_idx(fnt_map(c));
    if (i < 0) return 0;
    const uint8_t *G = raw + i * 8;
    return (G[5] & 1) ? 0 : G[4] + bold;
}

/* word-wrapped fit, same rule as the firmware line breaker: break after the last space/maqaf */
static uint16_t fnt_fit(const uint8_t *raw, const uint16_t *ws, uint16_t n, uint32_t max_px, int bold) {
    uint32_t w = 0;
    int sp = -1;
    for (uint16_t i = 0; i < n; i++) {
        uint32_t aw = (uint32_t)fnt_adv(raw, ws[i], bold);
        if (aw && w + aw > max_px) return (uint16_t)(sp >= 0 ? sp + 1 : (i ? i : 1));
        w += aw;
        if (ws[i] == ' ' || ws[i] == '-' || ws[i] == 0x05BE) sp = i;
    }
    return n;
}

/* paginator callback (epub_fit_fn) */
static uint16_t ui_fit(void *ctx, const uint16_t *ws, uint16_t n, uint32_t max_px) {
    app_t *a = (app_t *)ctx;
    int tf = tf_of(&a->view);
    if (!tf || !fnt_covers(ws, n)) return 0;
    const uint8_t *raw = fnt_get(a, tf_face(tf), a->view.font_px);
    return raw ? fnt_fit(raw, ws, n, max_px, tf_bold(tf)) : 0;
}

typedef struct {
    app_t *a;
    const uint8_t *raw, *bmp;
    uint16_t c16[4];
    uint32_t c32[4];
    int top, clip_l, clip_r, bold, bx, badv;
} fdraw_t;

static void fnt_blit(fdraw_t *d, const uint8_t *G, int x0, int y0) {
    int w = G[0], h = G[1];
    if (!w || !h) return;
    app_t *a = d->a;
    const uint8_t *bm = d->bmp + (G[6] | (G[7] << 8));
    int st = (w + 3) >> 2;
    for (int yy = 0; yy < h; yy++) {
        int py = y0 + yy;
        if (py < a->clip_t || py >= a->clip_b || py < STATUS_H || py >= LCD_H) continue;
        const uint8_t *rowb = bm + yy * st;
        for (int xx = 0; xx < w; xx++) {
            int px = x0 + xx;
            if (px < d->clip_l || px >= d->clip_r) continue;
            uint8_t q = (rowb[xx >> 2] >> (6 - (xx & 3) * 2)) & 3;
            if (!q) continue;
            if (a->bpp32) ((uint32_t *)a->fb)[(uint32_t)py * a->stride + (uint32_t)px] = d->c32[q];
            else ((uint16_t *)a->fb)[(uint32_t)py * a->stride + (uint32_t)px] = d->c16[q];
        }
    }
}

static uint16_t mirror_ch(uint16_t c) {
    switch (c) {
        case '(': return ')'; case ')': return '(';
        case '[': return ']'; case ']': return '[';
        case '{': return '}'; case '}': return '{';
        case '<': return '>'; case '>': return '<';
        default: return c;
    }
}

/* one glyph at the pen, moving left (rtl) or right; vowel marks sit on the previous letter */
static void fnt_glyph(fdraw_t *d, uint16_t c, int rtl, int *pen) {
    c = fnt_map(c);
    if (rtl) c = mirror_ch(c);
    int i = fnt_idx(c);
    if (i < 0) return;
    const uint8_t *G = d->raw + i * 8;
    int top = d->top + (int8_t)G[3];
    if (G[5] & 1) {
        if (d->badv <= 0) return;
        int w = G[0];
        int x = (G[5] & 2) ? d->bx + d->badv - w - 1 : (G[5] & 4) ? d->bx + 1 : d->bx + (d->badv - w) / 2;
        fnt_blit(d, G, x, top);
        return;
    }
    int adv = G[4] + d->bold;
    int x = rtl ? *pen - adv : *pen;
    fnt_blit(d, G, x + (int8_t)G[2], top);
    if (d->bold) fnt_blit(d, G, x + 1 + (int8_t)G[2], top);
    d->bx = x; d->badv = G[4];
    *pen = rtl ? x : x + adv;
}

static int ch_rtl(uint16_t c) { return (c >= 0x0590 && c <= 0x08FF) || (c >= 0xFB1D && c <= 0xFDFF); }
static int ch_ltr(uint16_t c) {
    return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= 0x00C0 && c <= 0x024F);
}

/* end of a run written against the line direction: it takes the opposite-direction letters and
   the spaces/punctuation between them ("New York", "3.14", "עם ישראל" inside English) */
static uint16_t opp_run_end(const uint16_t *ws, uint16_t i, uint16_t n, int rtl_base) {
    uint16_t last = i;
    for (uint16_t j = i; j < n; j++) {
        uint16_t c = ws[j];
        if (rtl_base ? ch_ltr(c) : ch_rtl(c)) last = j;
        else if (rtl_base ? ch_rtl(c) : ch_ltr(c)) break;
    }
    return (uint16_t)(last + 1);
}

/* draw one line with an embedded face: rtl = paragraph direction (bidi runs reordered),
   align = where the line sits, everything clipped to [x, x+w) */
static void fnt_draw_line(app_t *a, int x, int y, int w, int h, const uint16_t *ws, uint16_t len,
                          uint16_t c, uint16_t bg, uint8_t px, uint32_t align, int rtl, int tf) {
    if (!ws || !len || w <= 0 || h <= 0 || !a->fb) return;
    int face = tf_face(tf);
    const uint8_t *raw = fnt_get(a, face, px);
    if (!raw) { txt_w(x, y, w, h, ws, len, c, px, align); return; }
    fdraw_t d;
    d.a = a; d.raw = raw; d.bmp = raw + FONT_NG * 8; d.bold = tf_bold(tf); d.bx = 0; d.badv = 0;
    for (uint8_t q = 0; q < 4; q++) { d.c16[q] = blend16(c, bg, q); d.c32[q] = c16_to_32(d.c16[q]); }
    d.top = y + (h - (int)font_blobs[face * FONT_NSIZES + a->fsi].line) / 2;
    d.clip_l = x < 0 ? 0 : x;
    d.clip_r = (x + w > LCD_W) ? LCD_W : x + w;
    int total = 0;
    for (uint16_t i = 0; i < len; i++) total += fnt_adv(raw, ws[i], d.bold);
    int left = (align == ALIGN_LEFT_VMID) ? x : (align == ALIGN_RIGHT_VMID) ? x + w - total : x + (w - total) / 2;
    if (total > w) left = rtl ? x + w - total : x;          /* keep the start of the line visible */
    uint16_t i = 0;
    if (rtl) {
        int pen = left + total;
        while (i < len) {
            if (ch_ltr(ws[i])) {
                uint16_t j = opp_run_end(ws, i, len, 1);
                int rw = 0;
                for (uint16_t k = i; k < j; k++) rw += fnt_adv(raw, ws[k], d.bold);
                pen -= rw;
                int p2 = pen;
                for (uint16_t k = i; k < j; k++) fnt_glyph(&d, ws[k], 0, &p2);
                i = j;
            } else fnt_glyph(&d, ws[i++], 1, &pen);
        }
    } else {
        int pen = left;
        while (i < len) {
            if (ch_rtl(ws[i])) {
                uint16_t j = opp_run_end(ws, i, len, 0);
                int rw = 0;
                for (uint16_t k = i; k < j; k++) rw += fnt_adv(raw, ws[k], d.bold);
                int p2 = pen + rw;
                for (uint16_t k = i; k < j; k++) fnt_glyph(&d, ws[k], 1, &p2);
                pen += rw;
                i = j;
            } else fnt_glyph(&d, ws[i++], 0, &pen);
        }
    }
}


static void draw_bar(app_t *a, const char *title) {
    const theme_t *t = TH(a);
    fill(a, 0, STATUS_H, LCD_W, BAR_H, t->bar);
    fill(a, 0, STATUS_H + BAR_H - 2, LCD_W, 2, t->accent);
    txt(a, 6, STATUS_H, LCD_W - 12, BAR_H - 2, title, t->bar_fg, 16, ALIGN_CENTER_VMID);
}

static void draw_softkeys(app_t *a, const char *lsk, const char *mid, const char *rsk) {
    const theme_t *t = TH(a);
    int y = LCD_H - SK_H;
    fill(a, 0, y, LCD_W, SK_H, t->bar);
    fill(a, 0, y, LCD_W, 1, t->dim);
    if (lsk) txt(a, 4, y, 78, SK_H, lsk, t->bar_fg, 15, ALIGN_LEFT_VMID);
    /* the square centre key (OK) does what the left soft key does: say so on every screen */
    if (!mid && lsk) mid = T("אישור", "OK");
    if (mid) {
        fill(a, 86, y + SK_H / 2 - 5, 10, 10, t->bar_fg);              /* small square = the centre key */
        fill(a, 88, y + SK_H / 2 - 3, 6, 6, t->bar);
        txt(a, 98, y, 60, SK_H, mid, t->bar_fg, 14, ALIGN_CENTER_VMID);
    }
    if (rsk) txt(a, 158, y, 78, SK_H, rsk, t->bar_fg, 15, ALIGN_RIGHT_VMID);
}

/* ===================== persistence ===================== */

static void data_path(uint16_t *out, char drive, const char *name) {
    char p[48];
    p[0] = drive; p[1] = ':'; p[2] = '\\'; p[3] = 0;
    k_strlcpy(p + 3, "EPUBdata", sizeof(p) - 3);
    if (name) { str_append(p, sizeof(p), "\\"); str_append(p, sizeof(p), name); }
    k_ascii_to_wstr(out, p, 48);
}

/* Load the newest valid copy among D:/E: x slot a/b. Returns 1 if found. */
static int rec_load(app_t *a, const char *base, void *buf, uint32_t size, uint32_t magic) {
    static const char drives[2] = { 'D', 'E' };
    static const char slots[2] = { 'a', 'b' };
    uint8_t *tmp = (uint8_t *)os_alloc(size);
    if (!tmp) return 0;
    int found = 0;
    uint32_t best_seq = 0;
    for (int d = 0; d < 2; d++) {
        for (int s = 0; s < 2; s++) {
            char nm[32];
            k_strlcpy(nm, base, sizeof(nm));
            char sfx[7] = { '_', slots[s], '.', 'd', 'a', 't', 0 };
            str_append(nm, sizeof(nm), sfx);
            data_path(a->wpath, drives[d], nm);
            SFS_HANDLE h = FN_SFS_CreateFile(a->wpath, SFS_MODE_READ_EXIST, 0, 0);
            if (!h) continue;
            uint32_t rd = 0;
            uint32_t rc = FN_SFS_ReadFile(h, tmp, size, &rd, NULL);
            FN_SFS_CloseFile(h);
            if (rc != 0 || rd != size) continue;
            uint32_t m = ((uint32_t *)tmp)[0], seq = ((uint32_t *)tmp)[1];
            uint32_t crc = *(uint32_t *)(tmp + size - 4);
            if (m != magic || crc != crc32_fnv(tmp, size - 4)) continue;
            if (!found || seq > best_seq) {
                k_memcpy(buf, tmp, size);
                best_seq = seq;
                found = 1;
            }
        }
    }
    os_free(tmp);
    return found;
}

/* Write to the slot not holding the newest copy; try D: then E:. */
static int rec_save(app_t *a, const char *base, void *buf, uint32_t size) {
    static const char drives[2] = { 'D', 'E' };
    uint32_t *w = (uint32_t *)buf;
    w[1] = w[1] + 1;   /* seq */
    *(uint32_t *)((uint8_t *)buf + size - 4) = crc32_fnv(buf, size - 4);
    char nm[32];
    k_strlcpy(nm, base, sizeof(nm));
    str_append(nm, sizeof(nm), (w[1] & 1) ? "_b.dat" : "_a.dat");
    for (int d = 0; d < 2; d++) {
        data_path(a->wpath, drives[d], NULL);
        FN_SFS_CreateDirectory(a->wpath, NULL);   /* ok if it already exists */
        data_path(a->wpath, drives[d], nm);
        SFS_HANDLE h = FN_SFS_CreateFile(a->wpath, SFS_MODE_WRITE_CREATE, 0, 0);
        if (!h) continue;
        uint32_t wr = 0;
        uint32_t rc = FN_SFS_WriteFile(h, buf, size, &wr, NULL);
        FN_SFS_CloseFile(h);
        if (rc == 0 && wr == size) return 1;
    }
    return 0;
}

static void settings_load(app_t *a) {
    if (!rec_load(a, "settings", &a->set, sizeof(a->set), SET_MAGIC)) {
        k_memset(&a->set, 0, sizeof(a->set));
        a->set.magic = SET_MAGIC;
        view_defaults(&a->set.view);
    }
    view_sanitize(&a->set.view);
    a->set.last_book[PATH_STORE - 1] = 0;
    a->set.last_dir[PATH_STORE - 1] = 0;
    for (int i = 0; i < MAX_RECENT; i++) a->set.recent[i][PATH_STORE - 1] = 0;
}

static void settings_save(app_t *a) { rec_save(a, "settings", &a->set, sizeof(a->set)); }

static void book_rec_name(app_t *a, char *out) {
    out[0] = 'b'; out[1] = 0;
    char hx[9];
    uint32_t h = wpath_hash(a->book_path);
    for (int i = 0; i < 8; i++) { uint32_t n = (h >> (28 - 4 * i)) & 0xF; hx[i] = (char)(n < 10 ? '0' + n : 'a' + n - 10); }
    hx[8] = 0;
    str_append(out, 16, hx);
}

static uint8_t progress_pct(app_t *a);

static void book_save(app_t *a) {
    if (!a->book_open) return;
    a->rec.magic = BOOK_MAGIC;
    a->rec.path_hash = wpath_hash(a->book_path);
    a->rec.chapter = a->book.cur_chapter;
    a->rec.off = a->pimg_on ? (uint32_t)a->pimg_y : (a->book.line_count && a->top_line < a->book.line_count) ? a->book.lines[a->top_line].text_off : 0;
    a->rec.view = a->view;
    a->rec.has_view = 1;
    a->rec.pct = progress_pct(a);
    char nm[16];
    book_rec_name(a, nm);
    rec_save(a, nm, &a->rec, sizeof(a->rec));
    a->moves = 0;
}

static void recent_push(app_t *a, const uint16_t *path) {
    if (k_wstrlen(path) >= PATH_STORE) return;
    int found = MAX_RECENT - 1;
    for (int i = 0; i < MAX_RECENT; i++) if (wstr_eq_ci(a->set.recent[i], path)) { found = i; break; }
    for (int i = found; i > 0; i--) k_memcpy(a->set.recent[i], a->set.recent[i - 1], sizeof(a->set.recent[0]));
    k_wstrcpy(a->set.recent[0], path, PATH_STORE);
}

/* ===================== scanned PDF pages ===================== */
/* rec.pad[0]: 0 automatic (picture when the page has no text), 1 always text, 2 always picture */
#define PIMG_MAX   (2600u * 1024u)
static const uint16_t PIMG_ZW[5] = { 240, 360, 480, 720, 960 };      /* 100% .. 400% of the screen width */

static void pimg_free(app_t *a) { os_free(a->pimg); a->pimg = NULL; a->pimg_on = 0; }

static int pimg_view_top(app_t *a) { return STATUS_H + (a->view.status == 0 ? 22 : 0); }
static int pimg_view_h(app_t *a) { return LCD_H - (a->view.status <= 1 ? 16 : 0) - pimg_view_top(a); }

static void pimg_clamp(app_t *a) {
    int32_t my = (int32_t)a->pimg_h - pimg_view_h(a), mx = (int32_t)a->pimg_w - LCD_W;
    if (a->pimg_y > my) a->pimg_y = my;
    if (a->pimg_y < 0) a->pimg_y = 0;
    if (a->pimg_x > mx) a->pimg_x = mx;
    if (a->pimg_x < 0) a->pimg_x = 0;
}

static int page_has_no_text(app_t *a) {
    const char *t = a->book.clean_utf8;
    return !t || a->book.clean_len == 0 || (a->book.clean_len == 3 && (uint8_t)t[0] == 0xE2 && (uint8_t)t[1] == 0x80 && (uint8_t)t[2] == 0x94);
}

/* after a PDF page was loaded: show it as a picture (scanned pages, or when the reader asked for it).
   mode/val as load_chapter_at: 0 = y position, 1 = bottom, 2 = fraction (1/10000 of the height) */
static void pimg_load(app_t *a, uint8_t mode, uint32_t val) {
    pimg_free(a);
    if (a->book.fmt != DOC_FMT_PDF || !a->book.pdf) return;
    uint8_t want = a->rec.pad[0];
    if (want == 1 || (want == 0 && !page_has_no_text(a))) return;
    if (a->pimg_zoom > 4) a->pimg_zoom = 0;
    int rc;
    uint32_t oh = 0;
    for (;;) {
        rc = pdf_page_image(&a->book, a->book.cur_chapter, PIMG_ZW[a->pimg_zoom], PIMG_MAX, &a->pimg, &oh);
        if ((rc == IMG_ERR_BIG || rc == IMG_ERR_MEM) && a->pimg_zoom > 0) { a->pimg_zoom--; continue; }   /* smaller zoom */
        break;
    }
    if (rc == 0 && a->pimg) {
        a->pimg_on = 1; a->pimg_w = PIMG_ZW[a->pimg_zoom]; a->pimg_h = oh;
        a->pimg_y = mode == 1 ? 0x7FFFFFFF : mode == 2 ? (int32_t)(((uint64_t)oh * val) / 10000u) : (int32_t)val;
        pimg_clamp(a);
        return;
    }
    a->pimg = NULL;
    if (rc == 1) { if (want == 2) k_strlcpy(a->toast, T("אין תמונה בעמוד זה - מוצג טקסט", "No picture on this page - text shown"), sizeof(a->toast)); return; }
    k_strlcpy(a->toast, rc == IMG_ERR_FMT ? T("סוג התמונה בעמוד אינו נתמך", "Page picture format not supported") :
                        rc == IMG_ERR_DATA ? T("התמונה בעמוד פגומה", "Page picture is damaged") :
                        T("אין מספיק זיכרון להצגת העמוד", "Not enough memory for this page"), sizeof(a->toast));
}

static void paint_pimg(app_t *a) {
    int top = pimg_view_top(a), vh = pimg_view_h(a);
    int night = (a->view.theme == 3);
    uint32_t w = a->pimg_w < LCD_W ? a->pimg_w : LCD_W;
    int x0 = (int)(LCD_W - w) / 2;
    for (int r = 0; r < vh; r++) {
        uint32_t sy = (uint32_t)(a->pimg_y + r);
        if (sy >= a->pimg_h) { fill(a, 0, top + r, LCD_W, vh - r, night ? 0 : 0xFFFF); break; }
        const uint8_t *src = a->pimg + sy * a->pimg_w + (uint32_t)a->pimg_x;
        uint32_t yy = (uint32_t)(top + r);
        if (a->bpp32) {
            uint32_t *row = (uint32_t *)a->fb + yy * a->stride + (uint32_t)x0;
            for (uint32_t x = 0; x < w; x++) { uint32_t g = night ? 255u - src[x] : src[x]; row[x] = 0xFF000000u | (g << 16) | (g << 8) | g; }
        } else {
            uint16_t *row = (uint16_t *)a->fb + yy * a->stride + (uint32_t)x0;
            for (uint32_t x = 0; x < w; x++) { uint32_t g = night ? 255u - src[x] : src[x]; row[x] = (uint16_t)(((g >> 3) << 11) | ((g >> 2) << 5) | (g >> 3)); }
        }
    }
}

/* ===================== reader layout & progress ===================== */

static void layout(app_t *a) {
    int top = STATUS_H + (a->view.status == 0 ? 22 : 0) + 3;
    int bot = LCD_H - (a->view.status <= 1 ? 16 : 0) - 2;
    int m = MARGIN_PX[a->view.margin & 3];
    a->text_x = m;
    a->text_w = LCD_W - 2 * m;
    a->text_y = top;
    a->text_h = bot - top;
    a->line_h = a->view.font_px + SPACING_PX[a->view.spacing & 3];
    a->lpp = (uint32_t)a->text_h / a->line_h;
    if (a->lpp < 1) a->lpp = 1;
}

static uint32_t max_top(app_t *a) {
    return (a->book.line_count > a->lpp) ? a->book.line_count - a->lpp : 0;
}

static uint8_t progress_pct(app_t *a) {
    if (!a->book_open || !a->book.total_uncomp) return 0;
    if (a->pimg_on && a->pimg_h && a->book.chapter_count) {
        uint32_t in = (uint32_t)(((uint64_t)a->pimg_y * 100u) / a->pimg_h);
        return (uint8_t)((a->book.cur_chapter * 100u + in) / a->book.chapter_count);
    }
    uint32_t before = 0;
    for (uint16_t i = 0; i < a->book.cur_chapter && i < a->book.chapter_count; i++) {
        uint32_t u = a->book.chapters[i].uncomp_size;
        if (u > EPUB_MAX_CHAPTER_SZ) u = EPUB_MAX_CHAPTER_SZ;
        before += u ? u : 1;
    }
    uint32_t cur = a->book.chapters[a->book.cur_chapter].uncomp_size;
    if (cur > EPUB_MAX_CHAPTER_SZ) cur = EPUB_MAX_CHAPTER_SZ;
    uint32_t off = (a->book.line_count && a->top_line < a->book.line_count) ? a->book.lines[a->top_line].text_off : 0;
    if (a->top_line >= max_top(a) && a->book.line_count) off = a->book.clean_len;
    uint64_t within = a->book.clean_len ? ((uint64_t)cur * off) / a->book.clean_len : 0;
    uint64_t pct = ((uint64_t)(before + within) * 100u) / a->book.total_uncomp;
    return (uint8_t)(pct > 100 ? 100 : pct);
}

/* ===================== jobs ===================== */

static void show_msg(app_t *a, const char *title, const char *text, uint8_t back) {
    k_strlcpy(a->msg_title, title, sizeof(a->msg_title));
    k_strlcpy(a->msg_text, text, sizeof(a->msg_text));
    a->back_screen = back;
    a->screen = SC_MSG;
}

static const char *err_text(app_t *a, int rc) {
    switch (rc) {
        case EPUB_ERR_OPEN:       return T("לא ניתן לפתוח את הקובץ. ייתכן שהכרטיס הוסר.", "Cannot open the file. The card may have been removed.");
        case EPUB_ERR_NOT_ZIP:    return T("הקובץ פגום או שהפורמט שלו אינו נתמך.", "The file is damaged or its format is not supported.");
        case EPUB_ERR_NO_CONTENT: return T("לא נמצא בקובץ טקסט שאפשר להציג.", "No readable text in this file.");
        case EPUB_ERR_NO_MEM:     return T("אין מספיק זיכרון לפתיחת הקובץ.", "Not enough memory to open this file.");
        default:                  return T("פרק פגום או דחיסה שאינה נתמכת.", "Damaged chapter or unsupported compression.");
    }
}

static int paginate(app_t *a) {
    layout(a);
    return epub_paginate_buf(&a->book, a->view.font_px, (uint32_t)a->text_w, (a->view.nikud & 1) ? 0 : 1, a->pagebuf,
                             tf_of(&a->view) ? ui_fit : NULL, a);
}

static void apply_backlight(app_t *a) {
    FN_MMIDEFAULT_TurnOnBackLight();
    FN_MMIDEFAULT_AllowTurnOffBackLight((a->set.keep_awake && a->screen == SC_READER) ? 0 : 1);
}

static void browser_free(app_t *a) {
    os_free(a->fe);   a->fe = NULL;
    os_free(a->pool); a->pool = NULL;
    a->fcount = 0; a->pool_used = 0;
}

static void close_book(app_t *a) {
    if (a->book_open) {
        book_save(a);
        epub_close(&a->book);
        a->book_open = 0;
    }
    pimg_free(a);
    if (a->set_dirty) { settings_save(a); a->set_dirty = 0; }
}

static int load_chapter_at(app_t *a, uint16_t ch, uint8_t mode, uint32_t val) {
    int rc = epub_load_chapter(&a->book, ch);
    if (rc != 0) return rc;
    if (paginate(a) != 0) return EPUB_ERR_NO_MEM;
    if (mode == 1) a->top_line = max_top(a);
    else if (mode == 2) {
        uint32_t off = (uint32_t)(((uint64_t)a->book.clean_len * val) / 10000u);
        a->top_line = epub_line_for_offset(&a->book, off);
    } else a->top_line = epub_line_for_offset(&a->book, val);
    if (a->top_line > max_top(a)) a->top_line = max_top(a);
    pimg_load(a, mode, val);
    return 0;
}

/* crash-loop guard + on-device diagnosis: persist how far the open got before each risky step.
   1 = reading the ZIP/OPF/NCX structure, 2 = loading/paginating the chapter, 3 = drawing the first page */
static void open_mark(app_t *a, uint8_t stage) {
    a->set.opening = 1;
    a->set.open_stage = stage;
    settings_save(a);
}

static void open_stage_cb(void *ctx, uint8_t stage) {
    open_mark((app_t *)ctx, stage);
}

static void job_open(app_t *a) {
    close_book(a);                       /* saves the OLD book under its own path */
    browser_free(a);
    k_wstrcpy(a->book_path, a->req_path, 260);
    /* crash-loop guard: remember that we are opening this book */
    int storable = k_wstrlen(a->book_path) < PATH_STORE;
    if (storable) {
        k_wstrcpy(a->set.last_book, a->book_path, PATH_STORE);
        open_mark(a, 1);
    }
    int rc = epub_open(&a->book, a->book_path, storable ? open_stage_cb : NULL, a);
    if (rc == 0) {
        a->book_open = 1;
        if (storable) open_mark(a, 2);
        char nm[16];
        book_rec_name(a, nm);
        k_memset(&a->rec, 0, sizeof(a->rec));
        if (!rec_load(a, nm, &a->rec, sizeof(a->rec), BOOK_MAGIC) || a->rec.path_hash != wpath_hash(a->book_path)) {
            k_memset(&a->rec, 0, sizeof(a->rec));
        }
        if (a->rec.bm_count > MAX_BM) a->rec.bm_count = 0;
        a->view = a->rec.has_view ? a->rec.view : a->set.view;
        view_sanitize(&a->view);
        uint16_t ch = a->rec.chapter < a->book.chapter_count ? a->rec.chapter : 0;
        rc = load_chapter_at(a, ch, 0, a->rec.off);
        if (rc != 0 && ch != 0) rc = load_chapter_at(a, 0, 0, 0);   /* saved chapter broken: start over */
        if (rc != 0) { epub_close(&a->book); a->book_open = 0; }
    }
    if (storable) {
        if (rc == 0) {
            recent_push(a, a->book_path);
            open_mark(a, 3);          /* stays armed until the first page has been drawn (on_paint) */
        } else {
            a->set.opening = 0; a->set.open_stage = 0;
            a->set.last_book[0] = 0;
            settings_save(a);
        }
    }
    if (rc == 0) {
        a->screen = SC_READER;
        a->moves = 0;
        a->srch_valid = 0;
        if (a->book.doc_trunc) k_strlcpy(a->toast, T("הקובץ גדול מאוד: מוצג חלקו הראשון", "Very large file: first part shown"), sizeof(a->toast));
        else if (a->book.truncated) k_strlcpy(a->toast, T("הפרק ארוך מאוד והוצג חלקית", "Very long chapter shown partially"), sizeof(a->toast));
    } else {
        a->err = rc;
        if (a->cur_dir[0] || a->at_drives) {
            show_msg(a, T("שגיאה בפתיחת הקובץ", "Cannot open file"), err_text(a, rc), SC_BROWSER);
            a->job = JOB_SCAN;   /* rebuild the browser list behind the message */
        } else {
            show_msg(a, T("שגיאה בפתיחת הקובץ", "Cannot open file"), err_text(a, rc), SC_HOME);
        }
    }
    apply_backlight(a);
}

static void job_chapter(app_t *a) {
    uint16_t old = a->book.cur_chapter;
    int rc = load_chapter_at(a, a->pend_ch, a->pend_mode, a->pend_val);
    if (rc != 0) {
        /* go back to where we were; never leave the reader in a broken state */
        if (load_chapter_at(a, old, 0, 0) != 0) {
            epub_close(&a->book); a->book_open = 0;
            show_msg(a, T("שגיאה", "Error"), err_text(a, rc), SC_HOME);
            return;
        }
        show_msg(a, T("שגיאה בפרק", "Chapter error"), err_text(a, rc), SC_READER);
        return;
    }
    if (a->book.truncated) k_strlcpy(a->toast, T("הפרק ארוך מאוד והוצג חלקית", "Very long chapter shown partially"), sizeof(a->toast));
    book_save(a);
}

static void job_repag(app_t *a) {
    uint32_t off = (a->book.line_count && a->top_line < a->book.line_count) ? a->book.lines[a->top_line].text_off : 0;
    if (paginate(a) != 0) { show_msg(a, T("שגיאה", "Error"), err_text(a, EPUB_ERR_NO_MEM), SC_READER); return; }
    a->top_line = epub_line_for_offset(&a->book, off);
    if (a->top_line > max_top(a)) a->top_line = max_top(a);
}

static void job_search(app_t *a) {
    if (!a->book_open || a->search_wlen == 0) {
        k_strlcpy(a->toast, T("הקלד טקסט לחיפוש", "Enter text to search"), sizeof(a->toast));
        return;
    }
    a->search_w[a->search_wlen] = 0;
    k_wstr_to_utf8(a->search_u8, sizeof(a->search_u8), a->search_w);
    uint16_t ch0 = a->book.cur_chapter;
    uint32_t cur_off = (a->book.line_count && a->top_line < a->book.line_count) ? a->book.lines[a->top_line].text_off : 0;
    /* "find next": continue after the previous hit while it is on the current page or later */
    uint32_t from = (a->srch_valid && a->srch_ch == ch0 && a->srch_off >= cur_off) ? a->srch_off + 1 : cur_off;
    uint16_t out_ch = 0;
    uint32_t out_off = 0;
    int found = epub_search(&a->book, a->search_u8, ch0, from, &out_ch, &out_off);
    /* the search may have loaded other chapters: rebuild the line table before using it */
    if (a->book.cur_chapter != ch0 || a->book.line_count == 0) {
        if (paginate(a) != 0) {
            close_book(a);
            show_msg(a, T("שגיאה", "Error"), err_text(a, EPUB_ERR_NO_MEM), SC_HOME);
            return;
        }
        if (!found) a->top_line = epub_line_for_offset(&a->book, cur_off);
        if (a->book.fmt == DOC_FMT_PDF) pimg_load(a, 0, 0);
    }
    if (found) {
        a->top_line = epub_line_for_offset(&a->book, out_off);
        a->srch_valid = 1; a->srch_ch = out_ch; a->srch_off = out_off;
        k_strlcpy(a->toast, T("נמצא", "Found"), sizeof(a->toast));
    } else {
        k_strlcpy(a->toast, T("לא נמצא", "Not found"), sizeof(a->toast));
    }
    if (a->top_line > max_top(a)) a->top_line = max_top(a);
    book_save(a);
}

/* ---- directory scan ---- */

static uint8_t detect_ext_fmt(const uint16_t *n) {
    if (k_wstr_ends_with_ci(n, ".epub")) return DOC_FMT_EPUB;
    if (k_wstr_ends_with_ci(n, ".pdf"))  return DOC_FMT_PDF;
    if (k_wstr_ends_with_ci(n, ".docx")) return DOC_FMT_DOCX;
    if (k_wstr_ends_with_ci(n, ".doc"))  return DOC_FMT_DOC;
    if (k_wstr_ends_with_ci(n, ".txt") || k_wstr_ends_with_ci(n, ".log") ||
        k_wstr_ends_with_ci(n, ".md")  || k_wstr_ends_with_ci(n, ".csv")) return DOC_FMT_TXT;
    if (k_wstr_ends_with_ci(n, ".rtf"))  return DOC_FMT_RTF;
    if (k_wstr_ends_with_ci(n, ".html") || k_wstr_ends_with_ci(n, ".htm") ||
        k_wstr_ends_with_ci(n, ".xhtml") || k_wstr_ends_with_ci(n, ".fb2")) return DOC_FMT_HTML;
    return 0;
}

static int fmt_matches_filter(uint8_t fmt, uint8_t flt) {
    if (flt == 5) return 1;
    if (flt == 0) return fmt != 0;
    if (flt == 1) return fmt == DOC_FMT_EPUB;
    if (flt == 2) return fmt == DOC_FMT_PDF;
    if (flt == 3) return fmt == DOC_FMT_DOCX || fmt == DOC_FMT_DOC;
    if (flt == 4) return fmt == DOC_FMT_TXT || fmt == DOC_FMT_RTF || fmt == DOC_FMT_HTML;
    return 1;
}

static int fe_cmp(const app_t *a, const fentry_t *x, const fentry_t *y) {
    if (x->is_dir != y->is_dir) return x->is_dir ? -1 : 1;
    const uint16_t *p = a->pool + x->name_off, *q = a->pool + y->name_off;
    for (uint32_t i = 0;; i++) {
        uint16_t c1 = i < x->name_len ? p[i] : 0, c2 = i < y->name_len ? q[i] : 0;
        if (c1 >= 'A' && c1 <= 'Z') c1 = (uint16_t)(c1 + 32);
        if (c2 >= 'A' && c2 <= 'Z') c2 = (uint16_t)(c2 + 32);
        if (c1 != c2) return (int)c1 - (int)c2;
        if (!c1) return 0;
    }
}

static void job_scan(app_t *a) {
    a->sel = 0; a->scroll = 0;
    a->scan_failed = 0;
    if (a->at_drives) { browser_free(a); return; }
    if (!a->fe) a->fe = (fentry_t *)os_alloc(MAX_FILES * sizeof(fentry_t));
    if (!a->pool) a->pool = (uint16_t *)os_alloc(POOL_WCHARS * sizeof(uint16_t));
    SFS_FIND_DATA_T *fd = (SFS_FIND_DATA_T *)os_alloc(sizeof(SFS_FIND_DATA_T));
    a->fcount = 0; a->pool_used = 0;
    if (!a->fe || !a->pool || !fd) {
        os_free(fd); browser_free(a);
        a->scan_failed = 2;
        return;
    }
    k_wstrcpy(a->wpath, a->cur_dir, 260);
    wstr_append_ascii(a->wpath, 300, "*");
    SFS_HANDLE fh = FN_SFS_FindFirstFile(a->wpath, fd);
    if (!fh) {
        a->scan_failed = 1;
    } else {
        do {
            fd->name[255] = 0;
            const uint16_t *n = fd->name;
            if (!n[0]) continue;
            if (n[0] == '.' && (n[1] == 0 || (n[1] == '.' && n[2] == 0))) continue;
            int is_dir = (fd->attr & SFS_ATTR_DIR) ? 1 : 0;
            uint8_t fmt = is_dir ? 0 : detect_ext_fmt(n);
            if (!is_dir && !fmt_matches_filter(fmt, a->fmt_filter)) continue;
            uint32_t len = k_wstrlen(n);
            if (len > NAME_MAX_W) len = NAME_MAX_W;
            if (a->fcount >= MAX_FILES || a->pool_used + len + 1 > POOL_WCHARS) break;
            fentry_t *e = &a->fe[a->fcount++];
            e->name_off = (uint16_t)a->pool_used;
            e->name_len = (uint16_t)len;
            e->is_dir = (uint8_t)is_dir;
            e->is_epub = fmt;
            e->size = fd->length;
            k_memcpy(a->pool + a->pool_used, n, len * 2);
            a->pool[a->pool_used + len] = 0;
            a->pool_used += len + 1;
        } while (FN_SFS_FindNextFile(fh, fd) == 0);
        FN_SFS_FindClose(fh);
    }
    os_free(fd);
    /* insertion sort: folders first, then by name */
    for (int i = 1; i < a->fcount; i++) {
        fentry_t t = a->fe[i];
        int j = i - 1;
        while (j >= 0 && fe_cmp(a, &a->fe[j], &t) > 0) { a->fe[j + 1] = a->fe[j]; j--; }
        a->fe[j + 1] = t;
    }
    if (k_wstrlen(a->cur_dir) < PATH_STORE) k_wstrcpy(a->set.last_dir, a->cur_dir, PATH_STORE);
}

static void run_job(app_t *a) {
    uint8_t j = a->job;
    a->job = JOB_NONE;
    switch (j) {
        case JOB_SCAN:    job_scan(a); break;
        case JOB_OPEN:    job_open(a); if (a->job == JOB_SCAN) { a->job = JOB_NONE; job_scan(a); } break;
        case JOB_CHAPTER: job_chapter(a); break;
        case JOB_REPAG:   job_repag(a); break;
        case JOB_SEARCH:  job_search(a); break;
        default: break;
    }
}

/* ===================== painting ===================== */

static void request_paint(app_t *a) {
    if (a->paint_pending && ++a->keys_since_post < 3) return;
    a->paint_pending = 1;
    a->keys_since_post = 0;
    if (!FN_MMK_PostMsg(a->win, MSG_FULL_PAINT, NULL, 0)) a->paint_pending = 0;
}

static void paint_loading(app_t *a) {
    const theme_t *t = TH(a);
    fill(a, 30, 130, 180, 50, t->accent);
    fill(a, 32, 132, 176, 46, t->bar);
    txt(a, 32, 132, 176, 46, T("טוען...", "Loading..."), t->bar_fg, 18, ALIGN_CENTER_VMID);
}

typedef void (*row_fn)(app_t *a, int idx);   /* fills a->row_l / a->row_v */

static void paint_list(app_t *a, const char *title, int count, row_fn fn, const char *lsk, const char *mid, const char *rsk) {
    const theme_t *t = TH(a);
    int y0 = STATUS_H + BAR_H;
    int vis = (LCD_H - SK_H - y0) / ROW_H;
    if (a->sel >= count) a->sel = count ? count - 1 : 0;
    if (a->sel < 0) a->sel = 0;
    if (a->sel < a->scroll) a->scroll = a->sel;
    if (a->sel >= a->scroll + vis) a->scroll = a->sel - vis + 1;
    if (a->scroll < 0) a->scroll = 0;

    fill(a, 0, y0, LCD_W, LCD_H - SK_H - y0, t->bg);
    draw_bar(a, title);
    for (int r = 0; r < vis && a->scroll + r < count; r++) {
        int idx = a->scroll + r, ry = y0 + r * ROW_H;
        int is_sel = (idx == a->sel);
        a->row_l[0] = 0; a->row_v[0] = 0;
        fn(a, idx);
        if (is_sel) fill(a, 0, ry, LCD_W, ROW_H, t->accent);
        else fill(a, 6, ry + ROW_H - 1, LCD_W - 12, 1, t->dim);
        uint16_t fg = is_sel ? t->sel_fg : t->fg;
        if (a->row_v[0]) {
            int vw = 70;
            if (a->is_heb) {
                txt(a, 8, ry, vw, ROW_H, a->row_v, is_sel ? t->sel_fg : t->dim, 13, ALIGN_LEFT_VMID);
                txt(a, 8 + vw + 4, ry, LCD_W - 24 - vw, ROW_H, a->row_l, fg, 16, ALIGN_RIGHT_VMID);
            } else {
                txt(a, 8, ry, LCD_W - 24 - vw, ROW_H, a->row_l, fg, 16, ALIGN_LEFT_VMID);
                txt(a, LCD_W - 8 - vw, ry, vw, ROW_H, a->row_v, is_sel ? t->sel_fg : t->dim, 13, ALIGN_RIGHT_VMID);
            }
        } else {
            txt(a, 8, ry, LCD_W - 16, ROW_H, a->row_l, fg, 16, ui_align(a));
        }
    }
    if (count > vis) {   /* scroll indicator */
        int track = vis * ROW_H;
        int th = track * vis / count; if (th < 8) th = 8;
        int ty = y0 + (track - th) * a->scroll / (count - vis);
        fill(a, LCD_W - 3, y0, 3, track, t->bar);
        fill(a, LCD_W - 3, ty, 3, th, t->dim);
    }
    draw_softkeys(a, lsk, mid, rsk);
}

/* ---- home ---- */
enum { H_CONTINUE = 1, H_OPEN, H_RECENT0, H_SETTINGS = 20, H_HELP, H_EXIT };

static int home_items(app_t *a, int *items) {
    int n = 0;
    if (a->set.last_book[0]) items[n++] = H_CONTINUE;
    items[n++] = H_OPEN;
    for (int i = 0; i < MAX_RECENT; i++) {
        if (!a->set.recent[i][0]) continue;
        if (a->set.last_book[0] && wstr_eq_ci(a->set.recent[i], a->set.last_book)) continue;
        items[n++] = H_RECENT0 + i;
    }
    items[n++] = H_SETTINGS;
    items[n++] = H_HELP;
    items[n++] = H_EXIT;
    return n;
}

static void name_of_path(app_t *a, const uint16_t *p, char *out, size_t cap) {
    k_wstr_to_utf8(out, cap, wbasename(p));
    size_t l = k_strlen(out);
    for (size_t k = l; k > 1 && l - k <= 5; k--)          /* drop a short extension (.epub .docx .txt ...) */
        if (out[k - 1] == '.') { out[k - 1] = 0; break; }
    (void)a;
}

static void row_home(app_t *a, int idx) {
    int items[16];
    home_items(a, items);
    int it = items[idx];
    if (it == H_CONTINUE) {
        k_strlcpy(a->row_l, T("המשך: ", "Continue: "), sizeof(a->row_l));
        name_of_path(a, a->set.last_book, a->u8a, sizeof(a->u8a));
        str_append(a->row_l, sizeof(a->row_l), a->u8a);
    } else if (it == H_OPEN) {
        k_strlcpy(a->row_l, T("פתח קובץ...", "Open a file..."), sizeof(a->row_l));
    } else if (it >= H_RECENT0 && it < H_RECENT0 + MAX_RECENT) {
        name_of_path(a, a->set.recent[it - H_RECENT0], a->row_l, sizeof(a->row_l));
        k_strlcpy(a->row_v, T("אחרון", "recent"), sizeof(a->row_v));
    } else if (it == H_SETTINGS) {
        k_strlcpy(a->row_l, T("הגדרות תצוגה", "Display settings"), sizeof(a->row_l));
    } else if (it == H_HELP) {
        k_strlcpy(a->row_l, T("עזרה ומקשים", "Help & keys"), sizeof(a->row_l));
    } else {
        k_strlcpy(a->row_l, T("יציאה", "Exit"), sizeof(a->row_l));
    }
}

/* ---- browser ---- */
static int browser_count(app_t *a) {
    if (a->at_drives) return 2;
    return 1 + a->fcount;   /* row 0 = up */
}

static void size_str(uint32_t sz, char *out, size_t cap) {
    out[0] = 0;
    if (sz >= 1024u * 1024u) {
        uint32_t mb10 = sz / (1024u * 1024u / 10u);
        str_append_num(out, cap, mb10 / 10); str_append(out, cap, "."); str_append_num(out, cap, mb10 % 10);
        str_append(out, cap, "MB");
    } else {
        str_append_num(out, cap, (sz + 1023) / 1024); str_append(out, cap, "KB");
    }
}

static void row_browser(app_t *a, int idx) {
    if (a->at_drives) {
        k_strlcpy(a->row_l, idx == 0 ? T("כרטיס זיכרון", "Memory card") : T("זיכרון הטלפון", "Phone memory"), sizeof(a->row_l));
        k_strlcpy(a->row_v, idx == 0 ? "E:" : "D:", sizeof(a->row_v));
        return;
    }
    if (idx == 0) {
        k_strlcpy(a->row_l, T(".. תיקייה קודמת", ".. Up one level"), sizeof(a->row_l));
        return;
    }
    const fentry_t *e = &a->fe[idx - 1];
    k_wstrcpy(a->wline, a->pool + e->name_off, e->name_len + 1);
    k_wstr_to_utf8(a->row_l, sizeof(a->row_l), a->wline);
    if (e->is_dir) k_strlcpy(a->row_v, T("תיקייה", "folder"), sizeof(a->row_v));
    else if (e->is_epub && e->is_epub <= 7) {
        static const char *const ftags[8] = { "", "EPUB ", "PDF ", "DOCX ", "DOC ", "TXT ", "RTF ", "HTML " };
        k_strlcpy(a->row_v, ftags[e->is_epub], sizeof(a->row_v));
        size_str(e->size, a->u8b, sizeof(a->u8b)); str_append(a->row_v, sizeof(a->row_v), a->u8b);
    } else {
        size_str(e->size, a->row_v, sizeof(a->row_v));
    }
}

static void paint_browser(app_t *a) {
    static const char *const flt_he[6] = { "#:מסמכים", "#:EPUB", "#:PDF", "#:Word", "#:TXT/RTF", "#:הכל" };
    static const char *const flt_en[6] = { "#:Docs", "#:EPUB", "#:PDF", "#:Word", "#:TXT/RTF", "#:All" };
    if (a->at_drives) k_strlcpy(a->u8a, T("בחר זיכרון", "Choose storage"), sizeof(a->u8a));
    else k_wstr_to_utf8(a->u8a, sizeof(a->u8a), a->cur_dir);
    paint_list(a, a->u8a, browser_count(a), row_browser, T("פתח", "Open"),
               a->is_heb ? flt_he[a->fmt_filter % 6] : flt_en[a->fmt_filter % 6], T("חזור", "Back"));
    if (!a->at_drives && a->fcount == 0) {
        const theme_t *t = TH(a);
        const char *m = a->scan_failed == 2 ? T("אין מספיק זיכרון לרשימה", "Not enough memory for the list")
                      : a->scan_failed == 1 ? T("התיקייה ריקה או שהכונן אינו זמין", "Folder empty or drive not available")
                      : T("אין כאן מסמכים תואמים", "No matching documents here");
        txt(a, 10, STATUS_H + BAR_H + ROW_H + 30, LCD_W - 20, 40, m, t->dim, 15, ALIGN_CENTER_VMID);
    }
}

/* ---- reader ---- */
static int first_strong_rtl(const uint16_t *w, uint16_t n) {
    for (uint16_t i = 0; i < n; i++) {
        uint16_t c = w[i];
        if (c >= 0x0590 && c <= 0x08FF) return 1;      /* Hebrew / Arabic */
        if (c >= 0xFB1D && c <= 0xFDFF) return 1;      /* Hebrew/Arabic presentation forms */
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= 0x00C0 && c <= 0x024F) || (c >= 0x0400 && c <= 0x04FF)) return 0;
    }
    return -1;
}

static void paint_reader(app_t *a) {
    const theme_t *t = TH(a);
    layout(a);
    fill(a, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, t->bg);
    uint8_t pct = progress_pct(a);

    if (a->view.status == 0) {
        fill(a, 0, STATUS_H, LCD_W, 22, t->bar);
        const char *ct = a->book.chapters[a->book.cur_chapter].title;
        k_strlcpy(a->u8a, ct[0] ? ct : a->book.book_title, sizeof(a->u8a));
        txt(a, 44, STATUS_H, LCD_W - 50, 20, a->u8a, t->bar_fg, 13, ui_align(a));
        a->u8b[0] = 0; str_append_num(a->u8b, sizeof(a->u8b), pct); str_append(a->u8b, sizeof(a->u8b), "%");
        txt(a, 4, STATUS_H, 40, 20, a->u8b, t->accent, 13, ALIGN_LEFT_VMID);
        fill(a, 0, STATUS_H + 20, LCD_W, 2, t->dim);
        fill(a, 0, STATUS_H + 20, LCD_W * pct / 100, 2, t->accent);
    }

    if (a->pimg_on) {
        paint_pimg(a);
        if (a->view.status <= 1) {
            int fy = LCD_H - 16;
            fill(a, 0, fy, LCD_W, 16, t->bg);
            if (a->toast[0]) { txt(a, 4, fy, LCD_W - 8, 16, a->toast, t->accent, 13, ALIGN_CENTER_VMID); a->toast[0] = 0; }
            else {
                a->u8b[0] = 0;
                str_append(a->u8b, sizeof(a->u8b), T("דף ", "pg "));
                str_append_num(a->u8b, sizeof(a->u8b), a->book.cur_chapter + 1u); str_append(a->u8b, sizeof(a->u8b), "/"); str_append_num(a->u8b, sizeof(a->u8b), a->book.chapter_count);
                txt(a, 4, fy, 110, 16, a->u8b, t->dim, 12, ALIGN_LEFT_VMID);
                a->u8b[0] = 0;
                str_append_num(a->u8b, sizeof(a->u8b), (uint32_t)PIMG_ZW[a->pimg_zoom] * 100u / 240u); str_append(a->u8b, sizeof(a->u8b), "%");
                txt(a, 120, fy, 116, 16, a->u8b, t->dim, 12, ALIGN_RIGHT_VMID);
                /* position in the page */
                int32_t vh = pimg_view_h(a);
                if ((int32_t)a->pimg_h > vh) {
                    int32_t bar = vh * vh / (int32_t)a->pimg_h, by = pimg_view_top(a) + (int32_t)(((int64_t)a->pimg_y * vh) / (int32_t)a->pimg_h);
                    fill(a, LCD_W - 3, by, 3, bar < 6 ? 6 : bar, t->accent);
                }
            }
        } else if (a->toast[0]) {
            fill(a, 0, LCD_H - 18, LCD_W, 18, t->bar);
            txt(a, 4, LCD_H - 18, LCD_W - 8, 18, a->toast, t->bar_fg, 13, ALIGN_CENTER_VMID);
            a->toast[0] = 0;
        }
        return;
    }
    uint32_t strip = (a->view.nikud & 1) ? 0 : 1;
    int tf = tf_of(&a->view);
    a->clip_t = (int16_t)(a->text_y - 3); a->clip_b = (int16_t)(a->text_y + a->text_h + 3);
    for (uint32_t i = 0; i < a->lpp; i++) {
        uint32_t li = a->top_line + i;
        if (li >= a->book.line_count) break;
        const epub_line_t *ln = &a->book.lines[li];
        if (!ln->byte_len) continue;
        uint16_t n = (uint16_t)k_utf8_to_wstr(a->wline, 255, a->book.clean_utf8 + ln->text_off, ln->byte_len, (int)strip);
        while (n && a->wline[n - 1] == ' ') n--;
        if (!n) continue;
        int r = first_strong_rtl(a->wline, n);
        int rtl = (r == 1 || (r < 0 && a->is_heb));
        uint32_t al;
        if (a->view.align == 1) al = ALIGN_RIGHT_VMID;
        else if (a->view.align == 2) al = ALIGN_LEFT_VMID;
        else if (a->view.align == 3 || ln->is_heading) al = ALIGN_CENTER_VMID;
        else al = rtl ? ALIGN_RIGHT_VMID : ALIGN_LEFT_VMID;
        int y = a->text_y + (int)(i * a->line_h);
        uint16_t col = ln->is_heading ? t->head : t->fg;
        if (tf && !(ln->flags & LINE_SYSFONT)) fnt_draw_line(a, a->text_x, y, a->text_w, (int)a->line_h, a->wline, n, col, t->bg, a->view.font_px, al, rtl, tf);
        else txt_w(a->text_x, y, a->text_w, (int)a->line_h, a->wline, n, col, a->view.font_px, al);
    }
    a->clip_t = STATUS_H; a->clip_b = LCD_H;

    if (a->view.status <= 1) {
        int fy = LCD_H - 16;
        uint32_t lc = a->book.line_count ? a->book.line_count : 1;
        uint32_t pages = (lc + a->lpp - 1) / a->lpp;
        uint32_t page = a->top_line / a->lpp + 1;
        if (a->top_line >= max_top(a)) page = pages;
        if (a->toast[0]) {
            txt(a, 4, fy, LCD_W - 8, 16, a->toast, t->accent, 13, ALIGN_CENTER_VMID);
            a->toast[0] = 0;
        } else {
            a->u8b[0] = 0;
            str_append(a->u8b, sizeof(a->u8b), T("עמ' ", "p. "));
            str_append_num(a->u8b, sizeof(a->u8b), page); str_append(a->u8b, sizeof(a->u8b), "/"); str_append_num(a->u8b, sizeof(a->u8b), pages);
            txt(a, 70, fy, 100, 16, a->u8b, t->dim, 13, ALIGN_CENTER_VMID);
            a->u8b[0] = 0;
            str_append(a->u8b, sizeof(a->u8b), a->book.fmt == DOC_FMT_EPUB ? T("פרק ", "ch. ") : a->book.fmt == DOC_FMT_PDF ? T("דף ", "pg ") : T("חלק ", "pt "));
            str_append_num(a->u8b, sizeof(a->u8b), a->book.cur_chapter + 1u); str_append(a->u8b, sizeof(a->u8b), "/"); str_append_num(a->u8b, sizeof(a->u8b), a->book.chapter_count);
            txt(a, 4, fy, 66, 16, a->u8b, t->dim, 12, ALIGN_LEFT_VMID);
            if (a->view.status == 1) {
                a->u8b[0] = 0; str_append_num(a->u8b, sizeof(a->u8b), pct); str_append(a->u8b, sizeof(a->u8b), "%");
                txt(a, 176, fy, 60, 16, a->u8b, t->dim, 12, ALIGN_RIGHT_VMID);
            }
        }
    } else if (a->toast[0]) {
        fill(a, 0, LCD_H - 18, LCD_W, 18, t->bar);
        txt(a, 4, LCD_H - 18, LCD_W - 8, 18, a->toast, t->bar_fg, 13, ALIGN_CENTER_VMID);
        a->toast[0] = 0;
    }
}

/* ---- menu ---- */
enum { M_CONTINUE, M_SEARCH, M_SEARCH_NEXT, M_TOC, M_BOOKMARKS, M_ADD_BM, M_GOTO, M_SETTINGS, M_NIGHT, M_PAGEVIEW, M_OPEN, M_HOME, M_HELP, M_EXIT, M_COUNT };
static void row_menu(app_t *a, int idx) {
    static const char *const he[M_COUNT] = { "המשך קריאה", "חיפוש במסמך", "חפש את הבא", "תוכן עניינים", "סימניות", "הוסף סימניה כאן", "מעבר למיקום (%)",
                                             "הגדרות תצוגה", "מצב לילה", "הצג עמוד מקורי (PDF)", "פתח קובץ אחר", "מסך הבית", "עזרה ומקשים", "יציאה" };
    static const char *const en[M_COUNT] = { "Continue reading", "Search text", "Find next", "Table of contents", "Bookmarks", "Add bookmark here", "Go to position (%)",
                                             "Display settings", "Night mode", "Original page view (PDF)", "Open another file", "Home screen", "Help & keys", "Exit" };
    k_strlcpy(a->row_l, a->is_heb ? he[idx] : en[idx], sizeof(a->row_l));
    if (idx == M_NIGHT && a->view.theme == 3) k_strlcpy(a->row_l, T("מצב יום", "Day mode"), sizeof(a->row_l));
    if (idx == M_PAGEVIEW && a->pimg_on) k_strlcpy(a->row_l, T("הצג כטקסט", "Show as text"), sizeof(a->row_l));
    if (idx == M_BOOKMARKS) { a->row_v[0] = 0; str_append_num(a->row_v, sizeof(a->row_v), a->rec.bm_count); }
    if (idx == M_GOTO) { a->row_v[0] = 0; str_append_num(a->row_v, sizeof(a->row_v), progress_pct(a)); str_append(a->row_v, sizeof(a->row_v), "%"); }
}

static const char *part_word(app_t *a) {
    return a->book.fmt == DOC_FMT_EPUB ? T("פרק ", "Chapter ") : a->book.fmt == DOC_FMT_PDF ? T("דף ", "Page ") : T("חלק ", "Part ");
}

static void row_toc(app_t *a, int idx) {
    const char *ttl = a->book.chapters[idx].title;
    if (ttl[0]) k_strlcpy(a->row_l, ttl, sizeof(a->row_l));
    else { k_strlcpy(a->row_l, part_word(a), sizeof(a->row_l)); str_append_num(a->row_l, sizeof(a->row_l), (uint32_t)idx + 1); }
    if (idx == a->book.cur_chapter) k_strlcpy(a->row_v, T("כאן", "here"), sizeof(a->row_v));
}

static void row_bm(app_t *a, int idx) {
    const bmark_t *b = &a->rec.bm[idx];
    k_strlcpy(a->row_l, b->label[0] ? b->label : "...", sizeof(a->row_l));
    a->row_v[0] = 0; str_append_num(a->row_v, sizeof(a->row_v), b->pct); str_append(a->row_v, sizeof(a->row_v), "%");
}

/* ---- settings ---- */
enum { S_FONT, S_SPACING, S_MARGIN, S_ALIGN, S_THEME, S_SCROLL, S_NIKUD, S_STATUS, S_AWAKE, S_TYPEFACE, S_APPLY_ALL, S_RESET, S_COUNT };
static void row_settings(app_t *a, int idx) {
    static const char *const he[S_COUNT] = { "גודל טקסט", "ריווח שורות", "שוליים", "יישור", "רקע וצבעים", "צעד גלילה", "ניקוד",
                                             "שורת מצב", "מסך דלוק בקריאה", "גופן", "החל על כל הספרים", "איפוס לברירת מחדל" };
    static const char *const en[S_COUNT] = { "Text size", "Line spacing", "Margins", "Alignment", "Colours", "Scroll step", "Vowels (nikud)",
                                             "Status bar", "Keep screen on", "Typeface", "Apply to all books", "Reset to defaults" };
    k_strlcpy(a->row_l, a->is_heb ? he[idx] : en[idx], sizeof(a->row_l));
    const view_t *v = &a->view;
    a->row_v[0] = 0;
    switch (idx) {
        case S_FONT: str_append_num(a->row_v, sizeof(a->row_v), v->font_px); str_append(a->row_v, sizeof(a->row_v), "px");
                     if (a->book_open && a->book.fmt == DOC_FMT_PDF) str_append(a->row_v, sizeof(a->row_v), T(" זרימה", " reflow"));
                     break;
        case S_SPACING: { static const char *const h[4] = { "צפוף", "רגיל", "מרווח", "כפול" }, *const e[4] = { "tight", "normal", "wide", "double" };
                          k_strlcpy(a->row_v, a->is_heb ? h[v->spacing] : e[v->spacing], sizeof(a->row_v)); break; }
        case S_MARGIN: { static const char *const h[4] = { "צרים", "רגילים", "רחבים", "רחבים מאוד" }, *const e[4] = { "narrow", "normal", "wide", "x-wide" };
                         k_strlcpy(a->row_v, a->is_heb ? h[v->margin] : e[v->margin], sizeof(a->row_v)); break; }
        case S_ALIGN: { static const char *const h[4] = { "אוטומטי", "ימין", "שמאל", "מרכז" }, *const e[4] = { "auto", "right", "left", "center" };
                        k_strlcpy(a->row_v, a->is_heb ? h[v->align] : e[v->align], sizeof(a->row_v)); break; }
        case S_THEME: { static const char *const h[4] = { "נייר", "לבן", "ספיה", "לילה" }, *const e[4] = { "paper", "white", "sepia", "night" };
                        k_strlcpy(a->row_v, a->is_heb ? h[v->theme] : e[v->theme], sizeof(a->row_v)); break; }
        case S_SCROLL: { static const char *const h[4] = { "שורה", "2 שורות", "3 שורות", "חצי עמוד" }, *const e[4] = { "1 line", "2 lines", "3 lines", "half page" };
                         k_strlcpy(a->row_v, a->is_heb ? h[v->scroll] : e[v->scroll], sizeof(a->row_v)); break; }
        case S_NIKUD: k_strlcpy(a->row_v, (v->nikud & 1) ? T("מוצג", "shown") : T("מוסתר", "hidden"), sizeof(a->row_v)); break;
        case S_STATUS: { static const char *const h[3] = { "מלאה", "מינימלית", "ללא" }, *const e[3] = { "full", "minimal", "hidden" };
                         k_strlcpy(a->row_v, a->is_heb ? h[v->status] : e[v->status], sizeof(a->row_v)); break; }
        case S_AWAKE: k_strlcpy(a->row_v, a->set.keep_awake ? T("כן", "yes") : T("לא", "no"), sizeof(a->row_v)); break;
        case S_TYPEFACE: {
            static const char *const h[TF_COUNT] = { "גופן המכשיר", "פרנק-ריהל", "פרנק-ריהל מודגש" };
            static const char *const e[TF_COUNT] = { "phone font", "Frank Ruehl", "Frank Ruehl bold" };
            int tf = tf_of(v);
            k_strlcpy(a->row_v, a->is_heb ? h[tf] : e[tf], sizeof(a->row_v));
            break;
        }
        default: break;
    }
}

static void row_help(app_t *a, int idx) {
    static const char *const he[] = {
        "ימינה / 6: עמוד הבא", "שמאלה / 4: עמוד קודם", "למעלה/למטה, 2/8: גלילה",
        "1 / 3: פרק קודם / הבא", "* / #: הקטנה / הגדלת טקסט", "0: הוספת סימניה", "5: מסך מלא / שורת מצב",
        "7: תוכן עניינים", "9: סימניות", "אישור / מקש שמאלי: תפריט", "מקש ימני: חזרה", "המיקום נשמר לכל קובץ",
        "המקש המרובע המרכזי (אישור) פועל כמו המקש השמאלי העליון בכל המסכים",
        "PDF סרוק: * / # זום, 4/6 הזזה לצדדים, ימינה/שמאלה דף" };
    static const char *const en[] = {
        "Right / 6: next page", "Left / 4: previous page", "Up/Down, 2/8: scroll",
        "1 / 3: previous / next chapter", "* / #: smaller / larger text", "0: add bookmark", "5: full screen / status bar",
        "7: table of contents", "9: bookmarks", "OK / left soft key: menu", "Right soft key: back", "Position is saved per file",
        "The square centre key (OK) works like the left soft key on every screen",
        "Scanned PDF: * / # zoom, 4/6 pan sideways, right/left page" };
    k_strlcpy(a->row_l, a->is_heb ? he[idx] : en[idx], sizeof(a->row_l));
}
#define HELP_COUNT 14

static void paint_msg(app_t *a, int confirm) {
    const theme_t *t = TH(a);
    fill(a, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, t->bg);
    draw_bar(a, a->msg_title);
    /* wrap the message into up to 6 lines using the firmware line breaker */
    uint16_t n = (uint16_t)k_utf8_to_wstr(a->wline, 255, a->msg_text, k_strlen(a->msg_text), 0);
    GUISTR_STYLE_T st;
    k_memset(&st, 0, sizeof(st));
    FN_GUISTR_STYLE_Init(&st, ALIGN_CENTER_VMID, 17, t->fg);
    uint16_t pos = 0;
    int y = STATUS_H + BAR_H + 30;
    for (int l = 0; l < 6 && pos < n; l++) {
        uint16_t fit = 0, px = 0;
        FN_GUISTR_LineBreak(&st, a->wline + pos, (uint16_t)(n - pos), GUISTR_STATE_STD, LCD_W - 24, &fit, &px, GUISTR_STATE_WORDBREAK);
        if (fit == 0 || fit > n - pos) fit = (uint16_t)(n - pos > 14 ? 14 : n - pos);
        txt_w(12, y, LCD_W - 24, 26, a->wline + pos, fit, t->fg, 17, ALIGN_CENTER_VMID);
        pos = (uint16_t)(pos + fit);
        while (pos < n && a->wline[pos] == ' ') pos++;
        y += 26;
    }
    if (confirm) draw_softkeys(a, T("כן", "Yes"), NULL, T("לא", "No"));
    else draw_softkeys(a, T("אישור", "OK"), NULL, T("חזור", "Back"));
}

static void paint_goto(app_t *a) {
    const theme_t *t = TH(a);
    fill(a, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, t->bg);
    draw_bar(a, T("מעבר למיקום", "Go to position"));
    a->u8b[0] = 0; str_append_num(a->u8b, sizeof(a->u8b), (uint32_t)a->goto_pct); str_append(a->u8b, sizeof(a->u8b), "%");
    txt(a, 0, 110, LCD_W, 50, a->u8b, t->accent, 30, ALIGN_CENTER_VMID);
    fill(a, 20, 175, 200, 8, t->dim);
    fill(a, 20, 175, 200 * a->goto_pct / 100, 8, t->accent);
    txt(a, 10, 200, LCD_W - 20, 40, T("ימינה/שמאלה ±1  למעלה/למטה ±10", "Left/Right ±1  Up/Down ±10"), t->dim, 13, ALIGN_CENTER_VMID);
    draw_softkeys(a, T("עבור", "Go"), NULL, T("ביטול", "Cancel"));
}

static void paint_search(app_t *a) {
    const theme_t *t = TH(a);
    fill(a, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, t->bg);
    draw_bar(a, T("חיפוש במסמך", "Search document"));
    static const char *const mnames[3] = { "אבג", "ABC", "123" };
    txt(a, 12, STATUS_H + BAR_H + 8, LCD_W - 24, 22, mnames[a->search_mode % 3], t->accent, 14, ALIGN_RIGHT_VMID);
    fill(a, 12, STATUS_H + BAR_H + 34, LCD_W - 24, 34, t->bar);
    fill(a, 14, STATUS_H + BAR_H + 36, LCD_W - 28, 30, t->bg);
    if (a->search_wlen > 0) {
        txt_w(18, STATUS_H + BAR_H + 36, LCD_W - 36, 30, a->search_w, a->search_wlen, t->fg, 17,
              (a->search_mode == 0) ? ALIGN_RIGHT_VMID : ALIGN_LEFT_VMID);
    } else {
        txt(a, 18, STATUS_H + BAR_H + 36, LCD_W - 36, 30, T("הקלד מילה לחיפוש...", "Type word to search..."), t->dim, 15, ALIGN_CENTER_VMID);
    }
    txt(a, 10, STATUS_H + BAR_H + 84, LCD_W - 20, 48,
        T("2-9: אותיות   ימינה: תו הבא\n*: שפה/מצב   #: מחק   0: רווח",
          "2-9: letters   Right: next char\n*: mode   #: delete   0: space"), t->dim, 13, ALIGN_CENTER_VMID);
    draw_softkeys(a, T("חפש", "Find"), T("אישור", "OK"), T("חזור", "Back"));
}

static void paint_screen(app_t *a) {
    int items[16];
    switch (a->screen) {
        case SC_HOME:
            paint_list(a, T("קורא קבצים", "File Reader"), home_items(a, items), row_home, T("בחר", "Select"), NULL, T("יציאה", "Exit"));
            break;
        case SC_BROWSER: paint_browser(a); break;
        case SC_READER:  paint_reader(a); break;
        case SC_MENU:    paint_list(a, a->book.book_title, M_COUNT, row_menu, T("בחר", "Select"), NULL, T("חזור", "Back")); break;
        case SC_TOC:     paint_list(a, T("תוכן עניינים", "Contents"), a->book.chapter_count, row_toc, T("עבור", "Go"), NULL, T("חזור", "Back")); break;
        case SC_BOOKMARKS:
            paint_list(a, T("סימניות", "Bookmarks"), a->rec.bm_count, row_bm, T("מחק", "Delete"), T("אישור", "OK"), T("חזור", "Back"));
            if (a->rec.bm_count == 0)
                txt(a, 10, 120, LCD_W - 20, 60, T("אין סימניות. לחץ 0 בזמן קריאה.", "No bookmarks. Press 0 while reading."), TH(a)->dim, 15, ALIGN_CENTER_VMID);
            break;
        case SC_SETTINGS: {
            const theme_t *t = TH(a);
            paint_list(a, a->book_open ? T("הגדרות לספר זה", "Settings for this book") : T("הגדרות ברירת מחדל", "Default settings"),
                       S_COUNT, row_settings, T("שנה", "Change"), T("< >", "< >"), T("חזור", "Back"));
            int py = LCD_H - SK_H - 32;
            fill(a, 8, py, LCD_W - 16, 30, t->bar);
            fill(a, 9, py + 1, LCD_W - 18, 28, t->bg);
            /* live sample in the chosen typeface and size: "שָׁלוֹם Abc 123" */
            static const uint16_t prev_w[] = { 0x05E9, 0x05B8, 0x05C1, 0x05DC, 0x05D5, 0x05B9, 0x05DD, ' ', 'A', 'b', 'c', ' ', '1', '2', '3' };
            int tfp = tf_of(&a->view);
            a->clip_t = (int16_t)(py + 1); a->clip_b = (int16_t)(py + 29);
            if (tfp) fnt_draw_line(a, 12, py + 2, LCD_W - 24, 26, prev_w, 15, t->fg, t->bg, a->view.font_px, ALIGN_CENTER_VMID, 1, tfp);
            else txt_w(12, py + 2, LCD_W - 24, 26, prev_w, 15, t->fg, a->view.font_px, ALIGN_CENTER_VMID);
            a->clip_t = STATUS_H; a->clip_b = LCD_H;
            break;
        }
        case SC_HELP:    paint_list(a, T("עזרה ומקשים", "Help & keys"), HELP_COUNT, row_help, NULL, NULL, T("חזור", "Back")); break;
        case SC_MSG:     paint_msg(a, 0); break;
        case SC_CONFIRM: paint_msg(a, 1); break;
        case SC_GOTO:    paint_goto(a); break;
        case SC_SEARCH:  paint_search(a); break;
        default: break;
    }
}

static void on_paint(app_t *a) {
    a->paint_pending = 0;
    a->keys_since_post = 0;
    if (!FN_MMK_IsFocusWin(a->win)) return;   /* never draw over another window */
    if (!lcd_acquire(a)) return;
    if (a->screen == SC_READER && !a->book_open && a->job == JOB_NONE) a->screen = SC_HOME;
    if (a->job != JOB_NONE) {
        paint_loading(a);
        flush();
        run_job(a);
        if (!lcd_acquire(a)) return;
    }
    if (a->screen == SC_READER && !a->book_open) a->screen = SC_HOME;
    paint_screen(a);
    flush();
    if (a->set.opening && a->screen == SC_READER && a->book_open) {
        a->set.opening = 0; a->set.open_stage = 0;   /* first page drawn: the open really succeeded */
        settings_save(a);
    }
}

/* ===================== actions ===================== */

static void go_screen(app_t *a, uint8_t s) {
    a->screen = s;
    a->sel = 0; a->scroll = 0;
    apply_backlight(a);
}

static void open_browser(app_t *a) {
    if (a->set.last_dir[0]) { k_wstrcpy(a->cur_dir, a->set.last_dir, 260); a->at_drives = 0; }
    else { a->cur_dir[0] = 0; a->at_drives = 1; }
    go_screen(a, SC_BROWSER);
    a->job = JOB_SCAN;
}

static void start_open(app_t *a, const uint16_t *path) {
    k_wstrcpy(a->req_path, path, 260);
    a->job = JOB_OPEN;
}

static void request_chapter(app_t *a, uint16_t ch, uint8_t mode, uint32_t val) {
    if (!a->book_open || ch >= a->book.chapter_count) return;
    a->pend_ch = ch; a->pend_mode = mode; a->pend_val = val;
    a->job = JOB_CHAPTER;
}

static void note_move(app_t *a) {
    if (++a->moves >= 8) book_save(a);
}

static void move_lines(app_t *a, int delta) {
    uint32_t mt = max_top(a);
    if (delta > 0) {
        if (a->top_line < mt) {
            a->top_line += (uint32_t)delta;
            if (a->top_line > mt) a->top_line = mt;
        } else if (a->book.cur_chapter + 1 < a->book.chapter_count) {
            request_chapter(a, (uint16_t)(a->book.cur_chapter + 1), 0, 0);
        } else {
            k_strlcpy(a->toast, T("סוף הספר", "End of book"), sizeof(a->toast));
        }
    } else {
        uint32_t d = (uint32_t)(-delta);
        if (a->top_line > 0) a->top_line = (a->top_line > d) ? a->top_line - d : 0;
        else if (a->book.cur_chapter > 0) request_chapter(a, (uint16_t)(a->book.cur_chapter - 1), 1, 0);
        else k_strlcpy(a->toast, T("תחילת הספר", "Start of book"), sizeof(a->toast));
    }
    note_move(a);
}

static void add_bookmark(app_t *a) {
    if (a->rec.bm_count >= MAX_BM) {
        k_memcpy(&a->rec.bm[0], &a->rec.bm[1], sizeof(bmark_t) * (MAX_BM - 1));
        a->rec.bm_count = MAX_BM - 1;
    }
    bmark_t *b = &a->rec.bm[a->rec.bm_count++];
    k_memset(b, 0, sizeof(*b));
    b->chapter = a->book.cur_chapter;
    b->off = a->pimg_on ? (uint32_t)a->pimg_y : (a->book.line_count && a->top_line < a->book.line_count) ? a->book.lines[a->top_line].text_off : 0;
    b->pct = progress_pct(a);
    if (a->pimg_on) {                                       /* "דף 12" */
        k_strlcpy(b->label, T("דף ", "Page "), sizeof(b->label));
        str_append_num(b->label, sizeof(b->label), a->book.cur_chapter + 1u);
        book_save(a);
        k_strlcpy(a->toast, T("סימניה נוספה", "Bookmark added"), sizeof(a->toast));
        return;
    }
    /* label: first words of the first non-empty visible line */
    for (uint32_t i = a->top_line; i < a->book.line_count && i < a->top_line + a->lpp; i++) {
        const epub_line_t *ln = &a->book.lines[i];
        if (!ln->byte_len) continue;
        uint32_t n = ln->byte_len < sizeof(b->label) - 4 ? ln->byte_len : sizeof(b->label) - 4;
        while (n > 0 && ((uint8_t)a->book.clean_utf8[ln->text_off + n] & 0xC0) == 0x80) n--;   /* utf-8 boundary */
        k_memcpy(b->label, a->book.clean_utf8 + ln->text_off, n);
        b->label[n] = 0;
        break;
    }
    book_save(a);
    k_strlcpy(a->toast, T("סימניה נוספה", "Bookmark added"), sizeof(a->toast));
}

/* reading preferences changed while a file is open: they stay with this file (its record) and
   become the default for files opened later (saved with the settings) */
static void view_changed(app_t *a) {
    a->set.view = a->view;
    a->set_dirty = 1;
}

static void change_font(app_t *a, int dir) {
    int idx = 0;
    for (unsigned i = 0; i < sizeof(FONT_SIZES); i++) if (FONT_SIZES[i] == a->view.font_px) idx = (int)i;
    idx += dir;
    /* embedded typefaces exist in 14..26 px (FONT_SIZES[1..7]); the phone font in 12..30 */
    int lo = tf_of(&a->view) ? 1 : 0, hi = tf_of(&a->view) ? 7 : (int)sizeof(FONT_SIZES) - 1;
    if (idx < lo || idx > hi) {
        k_strlcpy(a->toast, dir > 0 ? T("גודל הטקסט המרבי", "Largest text size") : T("גודל הטקסט המזערי", "Smallest text size"), sizeof(a->toast));
        return;
    }
    a->view.font_px = FONT_SIZES[idx];
    if (a->book_open) { a->job = JOB_REPAG; a->dirty = 1; }
    view_changed(a);
}

static void settings_change(app_t *a, int idx, int dir) {
    view_t *v = &a->view;
    int repag = 0;
    switch (idx) {
        case S_FONT: change_font(a, dir); return;
        case S_SPACING: v->spacing = (uint8_t)((v->spacing + 4 + dir) % 4); break;
        case S_MARGIN:  v->margin = (uint8_t)((v->margin + 4 + dir) % 4); repag = 1; break;
        case S_ALIGN:   v->align = (uint8_t)((v->align + 4 + dir) % 4); break;
        case S_THEME:   v->theme = (uint8_t)((v->theme + 4 + dir) % 4); break;
        case S_SCROLL:  v->scroll = (uint8_t)((v->scroll + 4 + dir) % 4); break;
        case S_NIKUD:   v->nikud ^= 1; repag = 1; break;
        case S_STATUS:  v->status = (uint8_t)((v->status + 3 + dir) % 3); break;
        case S_AWAKE:   a->set.keep_awake ^= 1; settings_save(a); return;
        case S_TYPEFACE: {
            int tf = (tf_of(v) + TF_COUNT + dir) % TF_COUNT;
            v->nikud = (uint8_t)((v->nikud & 1u) | ((unsigned)tf << 1));
            if (tf && v->font_px < 14) v->font_px = 14;
            if (tf && v->font_px > 26) v->font_px = 26;
            repag = 1;
            break;
        }
        case S_APPLY_ALL:
            a->set.view = *v; settings_save(a);
            k_strlcpy(a->toast, T("נשמר כברירת מחדל", "Saved as default"), sizeof(a->toast));
            show_msg(a, T("הגדרות", "Settings"), T("ההגדרות יחולו על ספרים חדשים.", "These settings now apply to new books."), SC_SETTINGS);
            return;
        case S_RESET:
            view_defaults(v); repag = 1; break;
        default: return;
    }
    if (a->book_open) { a->dirty = 1; if (repag) a->job = JOB_REPAG; view_changed(a); }
    else { a->set.view = *v; settings_save(a); }
}

static void leave_settings(app_t *a) {
    if (a->book_open) {
        if (a->dirty) { book_save(a); a->dirty = 0; }
        go_screen(a, SC_READER);
    } else {
        settings_save(a);
        go_screen(a, SC_HOME);
    }
}

static void list_nav(app_t *a, uint8_t key, int count) {
    if (count <= 0) { a->sel = 0; return; }
    if (key == KEY_UP || key == KEY_2) a->sel = (a->sel > 0) ? a->sel - 1 : count - 1;
    else if (key == KEY_DOWN || key == KEY_8) a->sel = (a->sel + 1 < count) ? a->sel + 1 : 0;
    else if (key == KEY_LEFT || key == KEY_4) { a->sel -= 8; if (a->sel < 0) a->sel = 0; }
    else if (key == KEY_RIGHT || key == KEY_6) { a->sel += 8; if (a->sel >= count) a->sel = count - 1; }
}

/* returns 1 if the window was closed (ctx must not be touched afterwards) */
static int do_exit(app_t *a) {
    a->closing = 1;
    FN_MMK_CloseWin(a->win);
    return 1;
}

static void browser_up(app_t *a) {
    size_t l = k_wstrlen(a->cur_dir);
    if (l <= 3) { a->at_drives = 1; a->cur_dir[0] = 0; a->job = JOB_SCAN; return; }
    l--;                                     /* drop trailing '\' */
    while (l > 3 && a->cur_dir[l - 1] != '\\') l--;
    a->cur_dir[l] = 0;
    a->job = JOB_SCAN;
}

static int handle_key(app_t *a, uint8_t key, int is_repeat) {
    int nav_key = (key == KEY_UP || key == KEY_DOWN || key == KEY_2 || key == KEY_8 || key == KEY_LEFT || key == KEY_RIGHT || key == KEY_4 || key == KEY_6);
    if (is_repeat && !nav_key) return 0;
    int items[16];

    switch (a->screen) {
    case SC_HOME: {
        int n = home_items(a, items);
        if (key == KEY_RSK) return do_exit(a);
        if (nav_key) { list_nav(a, key, n); break; }
        if (key == KEY_OK || key == KEY_LSK || key == KEY_5) {
            int it = items[a->sel < n ? a->sel : 0];
            if (it == H_CONTINUE) start_open(a, a->set.last_book);
            else if (it == H_OPEN) open_browser(a);
            else if (it >= H_RECENT0 && it < H_RECENT0 + MAX_RECENT) start_open(a, a->set.recent[it - H_RECENT0]);
            else if (it == H_SETTINGS) { a->view = a->set.view; go_screen(a, SC_SETTINGS); }
            else if (it == H_HELP) { a->back_screen = SC_HOME; go_screen(a, SC_HELP); }
            else return do_exit(a);
        }
        break;
    }
    case SC_BROWSER: {
        int n = browser_count(a);
        if (nav_key) { list_nav(a, key, n); break; }
        if (key == KEY_HASH) { a->fmt_filter = (uint8_t)((a->fmt_filter + 1) % 6); a->job = JOB_SCAN; break; }
        if (key == KEY_RSK || key == KEY_STAR) {
            if (a->at_drives) { browser_free(a); go_screen(a, a->book_open ? SC_READER : SC_HOME); }
            else browser_up(a);
            break;
        }
        if (key == KEY_OK || key == KEY_LSK || key == KEY_5) {
            if (a->at_drives) {
                k_ascii_to_wstr(a->cur_dir, a->sel == 0 ? "E:\\" : "D:\\", 260);
                a->at_drives = 0; a->job = JOB_SCAN;
            } else if (a->sel == 0) {
                browser_up(a);
            } else if (a->sel - 1 < a->fcount) {
                const fentry_t *e = &a->fe[a->sel - 1];
                size_t dl = k_wstrlen(a->cur_dir);
                if (dl + e->name_len + 2 >= 260) { show_msg(a, T("שגיאה", "Error"), T("הנתיב ארוך מדי.", "Path is too long."), SC_BROWSER); break; }
                k_wstrcpy(a->wpath, a->cur_dir, 260);
                k_memcpy(a->wpath + dl, a->pool + e->name_off, e->name_len * 2);
                a->wpath[dl + e->name_len] = 0;
                if (e->is_dir) {
                    wstr_append_ascii(a->wpath, 260, "\\");
                    k_wstrcpy(a->cur_dir, a->wpath, 260);
                    a->job = JOB_SCAN;
                } else if (!e->is_epub && a->fmt_filter != 5) {
                    show_msg(a, T("קובץ לא נתמך", "Unsupported file"), T("פורמט קובץ זה אינו נתמך.", "This file format is not supported."), SC_BROWSER);
                } else {
                    start_open(a, a->wpath);
                }
            }
        }
        break;
    }
    case SC_READER: {
        if (!a->book_open) { go_screen(a, SC_HOME); break; }
        if (a->pimg_on) {                              /* scanned page: scroll, pan, real zoom */
            int32_t vh = pimg_view_h(a), st = vh / 3, ch = a->book.cur_chapter;
            int32_t y0 = a->pimg_y, x0 = a->pimg_x;
            int zoom_dir = 0;
            switch (key) {
                case KEY_DOWN: case KEY_8:
                    if (a->pimg_y + vh < (int32_t)a->pimg_h) { a->pimg_y += st; pimg_clamp(a); }
                    else if (ch + 1 < a->book.chapter_count) request_chapter(a, (uint16_t)(ch + 1), 0, 0);
                    else k_strlcpy(a->toast, T("סוף הקובץ", "End of file"), sizeof(a->toast));
                    break;
                case KEY_UP: case KEY_2:
                    if (a->pimg_y > 0) { a->pimg_y -= st; pimg_clamp(a); }
                    else if (ch > 0) request_chapter(a, (uint16_t)(ch - 1), 1, 0);
                    else k_strlcpy(a->toast, T("תחילת הקובץ", "Start of file"), sizeof(a->toast));
                    break;
                case KEY_6: case KEY_4:
                    if (a->pimg_w > LCD_W) { a->pimg_x += (key == KEY_6) ? LCD_W / 2 : -(LCD_W / 2); pimg_clamp(a); break; }
                    /* fall through: no zoom -> pages */
                    if (key == KEY_4) { if (ch > 0) request_chapter(a, (uint16_t)(ch - 1), 0, 0); break; }
                    if (ch + 1 < a->book.chapter_count) request_chapter(a, (uint16_t)(ch + 1), 0, 0);
                    break;
                case KEY_RIGHT: case KEY_3:
                    if (ch + 1 < a->book.chapter_count) request_chapter(a, (uint16_t)(ch + 1), 0, 0);
                    else k_strlcpy(a->toast, T("סוף הקובץ", "End of file"), sizeof(a->toast));
                    break;
                case KEY_LEFT: case KEY_1:
                    if (ch > 0) request_chapter(a, (uint16_t)(ch - 1), 0, 0);
                    else k_strlcpy(a->toast, T("תחילת הקובץ", "Start of file"), sizeof(a->toast));
                    break;
                case KEY_HASH: zoom_dir = 1; break;
                case KEY_STAR: zoom_dir = -1; break;
                default: goto reader_common;
            }
            if (zoom_dir) {
                int z = (int)a->pimg_zoom + zoom_dir;
                if (z < 0 || z > 4) { k_strlcpy(a->toast, zoom_dir > 0 ? T("זום מרבי", "Maximum zoom") : T("זום מזערי", "Minimum zoom"), sizeof(a->toast)); break; }
                uint32_t frac = a->pimg_h ? (uint32_t)(((uint64_t)a->pimg_y * 10000u) / a->pimg_h) : 0;
                a->pimg_zoom = (uint8_t)z;
                request_chapter(a, a->book.cur_chapter, 2, frac);      /* re-decoded at the new size */
                break;
            }
            if (a->pimg_y != y0 || a->pimg_x != x0) note_move(a);
            break;
        }
    reader_common:;
        int step = a->view.scroll == 3 ? (int)(a->lpp / 2 ? a->lpp / 2 : 1) : a->view.scroll + 1;
        int page = (int)a->lpp;                            /* exact pages: page numbers stay consistent */
        switch (key) {
            case KEY_DOWN: case KEY_8: move_lines(a, step); break;
            case KEY_UP: case KEY_2:   move_lines(a, -step); break;
            case KEY_RIGHT: case KEY_6: move_lines(a, page); break;
            case KEY_OK: go_screen(a, SC_MENU); break;
            case KEY_LEFT: case KEY_4: move_lines(a, -page); break;
            case KEY_1: if (a->book.cur_chapter > 0) request_chapter(a, (uint16_t)(a->book.cur_chapter - 1), 0, 0); break;
            case KEY_3: if (a->book.cur_chapter + 1 < a->book.chapter_count) request_chapter(a, (uint16_t)(a->book.cur_chapter + 1), 0, 0); break;
            case KEY_STAR: change_font(a, -1); break;
            case KEY_HASH: change_font(a, +1); break;
            case KEY_0: add_bookmark(a); break;
            case KEY_5: a->view.status = (a->view.status == 2) ? 0 : 2; a->dirty = 1; view_changed(a); book_save(a); break;
            case KEY_7: go_screen(a, SC_TOC); a->sel = a->book.cur_chapter; break;
            case KEY_9: go_screen(a, SC_BOOKMARKS); break;
            case KEY_LSK: go_screen(a, SC_MENU); break;
            case KEY_RSK: close_book(a); go_screen(a, SC_HOME); break;
            default: break;
        }
        break;
    }
    case SC_MENU:
        if (nav_key) { list_nav(a, key, M_COUNT); break; }
        if (key == KEY_RSK) { go_screen(a, SC_READER); break; }
        if (key == KEY_OK || key == KEY_LSK || key == KEY_5) {
            switch (a->sel) {
                case M_CONTINUE:    go_screen(a, SC_READER); break;
                case M_SEARCH:      a->search_key = 0; a->search_tap = 0; a->srch_valid = 0; go_screen(a, SC_SEARCH); break;
                case M_SEARCH_NEXT: go_screen(a, SC_READER); a->job = JOB_SEARCH; break;
                case M_TOC:         go_screen(a, SC_TOC); a->sel = a->book.cur_chapter; break;
                case M_BOOKMARKS: go_screen(a, SC_BOOKMARKS); break;
                case M_ADD_BM:    go_screen(a, SC_READER); add_bookmark(a); break;
                case M_GOTO:      go_screen(a, SC_GOTO); a->goto_pct = progress_pct(a); break;
                case M_SETTINGS:  go_screen(a, SC_SETTINGS); break;
                case M_NIGHT:     a->view.theme = (a->view.theme == 3) ? 0 : 3; a->dirty = 1; view_changed(a); book_save(a); go_screen(a, SC_READER); break;
                case M_PAGEVIEW:
                    go_screen(a, SC_READER);
                    if (a->book.fmt != DOC_FMT_PDF) { k_strlcpy(a->toast, T("זמין לקובצי PDF בלבד", "PDF files only"), sizeof(a->toast)); break; }
                    a->rec.pad[0] = a->pimg_on ? 1 : 2;
                    request_chapter(a, a->book.cur_chapter, 0, 0);
                    break;
                case M_OPEN:      open_browser(a); break;
                case M_HOME:      close_book(a); go_screen(a, SC_HOME); break;
                case M_HELP:      a->back_screen = SC_READER; go_screen(a, SC_HELP); break;
                default:          return do_exit(a);
            }
        }
        break;
    case SC_TOC:
        if (nav_key) { list_nav(a, key, a->book.chapter_count); break; }
        if (key == KEY_RSK) { go_screen(a, SC_READER); break; }
        if (key == KEY_OK || key == KEY_LSK || key == KEY_5) {
            uint16_t ch = (uint16_t)a->sel;
            go_screen(a, SC_READER);
            request_chapter(a, ch, 0, 0);
        }
        break;
    case SC_BOOKMARKS:
        if (nav_key) { list_nav(a, key, a->rec.bm_count); break; }
        if (key == KEY_RSK) { go_screen(a, SC_READER); break; }
        if (a->rec.bm_count == 0) break;
        if (key == KEY_LSK) {
            k_strlcpy(a->msg_title, T("מחיקת סימניה", "Delete bookmark"), sizeof(a->msg_title));
            k_strlcpy(a->msg_text, a->rec.bm[a->sel].label, sizeof(a->msg_text));
            a->screen = SC_CONFIRM;
        } else if (key == KEY_OK || key == KEY_5) {
            const bmark_t *b = &a->rec.bm[a->sel];
            go_screen(a, SC_READER);
            if (b->chapter == a->book.cur_chapter) {
                a->top_line = epub_line_for_offset(&a->book, b->off);
                if (a->top_line > max_top(a)) a->top_line = max_top(a);
                book_save(a);
            } else request_chapter(a, b->chapter, 0, b->off);
        }
        break;
    case SC_CONFIRM:
        if (key == KEY_LSK || key == KEY_OK) {
            int i = a->sel;
            if (i >= 0 && i < a->rec.bm_count) {
                for (int k = i; k + 1 < a->rec.bm_count; k++) a->rec.bm[k] = a->rec.bm[k + 1];
                a->rec.bm_count--;
                book_save(a);
            }
            a->screen = SC_BOOKMARKS;
            if (a->sel >= a->rec.bm_count) a->sel = a->rec.bm_count ? a->rec.bm_count - 1 : 0;
        } else if (key == KEY_RSK) a->screen = SC_BOOKMARKS;
        break;
    case SC_SETTINGS:
        if (key == KEY_UP || key == KEY_DOWN || key == KEY_2 || key == KEY_8) { list_nav(a, key, S_COUNT); break; }
        if (key == KEY_RSK) { leave_settings(a); break; }
        if (key == KEY_LEFT || key == KEY_4) settings_change(a, a->sel, -1);
        else if (key == KEY_RIGHT || key == KEY_6 || key == KEY_OK || key == KEY_LSK || key == KEY_5) settings_change(a, a->sel, +1);
        break;
    case SC_HELP:
        if (nav_key) { list_nav(a, key, HELP_COUNT); break; }
        if (key == KEY_RSK || key == KEY_OK || key == KEY_LSK) go_screen(a, a->back_screen == SC_READER && a->book_open ? SC_READER : SC_HOME);
        break;
    case SC_MSG:
        if (key == KEY_RSK || key == KEY_OK || key == KEY_LSK || key == KEY_5) {
            uint8_t b = a->back_screen;
            if (b == SC_READER && !a->book_open) b = SC_HOME;
            a->screen = b;
            if (b == SC_BROWSER && !a->fe && !a->at_drives) a->job = JOB_SCAN;
        }
        break;
    case SC_GOTO:
        if (key == KEY_LEFT || key == KEY_4) a->goto_pct -= 1;
        else if (key == KEY_RIGHT || key == KEY_6) a->goto_pct += 1;
        else if (key == KEY_DOWN || key == KEY_8) a->goto_pct -= 10;
        else if (key == KEY_UP || key == KEY_2) a->goto_pct += 10;
        else if (key == KEY_RSK) { go_screen(a, SC_READER); break; }
        else if (key == KEY_OK || key == KEY_LSK || key == KEY_5) {
            /* map overall % -> chapter + fraction using uncompressed chapter sizes */
            uint64_t target = ((uint64_t)a->book.total_uncomp * (uint32_t)a->goto_pct) / 100u;
            uint64_t acc = 0;
            uint16_t ch = 0;
            uint32_t frac = 0;
            for (ch = 0; ch < a->book.chapter_count; ch++) {
                uint32_t u = a->book.chapters[ch].uncomp_size;
                if (u > EPUB_MAX_CHAPTER_SZ) u = EPUB_MAX_CHAPTER_SZ;
                if (!u) u = 1;
                if (acc + u > target || ch + 1 == a->book.chapter_count) {
                    uint64_t f = ((target - acc) * 10000u) / u;
                    frac = (uint32_t)(f > 10000 ? 10000 : f);
                    break;
                }
                acc += u;
            }
            go_screen(a, SC_READER);
            request_chapter(a, ch, 2, frac);
            break;
        }
        if (a->goto_pct < 0) a->goto_pct = 0;
        if (a->goto_pct > 100) a->goto_pct = 100;
        break;
    case SC_SEARCH: {
        if (key == KEY_RSK) { go_screen(a, SC_READER); break; }
        if (key == KEY_OK || key == KEY_LSK) { go_screen(a, SC_READER); a->job = JOB_SEARCH; break; }
        if (key == KEY_STAR) { a->search_mode = (uint8_t)((a->search_mode + 1) % 3); a->search_key = 0; break; }
        if (key == KEY_HASH) { if (a->search_wlen > 0) a->search_wlen--; a->search_key = 0; break; }
        if (key == KEY_RIGHT) { a->search_key = 0; break; }
        if (key == KEY_0) {
            a->search_key = 0;
            if (a->search_wlen < 30) a->search_w[a->search_wlen++] = (a->search_mode == 2) ? '0' : ' ';
            break;
        }
        if (key >= KEY_1 && key <= KEY_9) {
            int d = (int)(key - KEY_1); /* 0..8 for keys 1..9 */
            uint16_t ch = 0;
            if (a->search_mode == 2) {
                ch = (uint16_t)('1' + d);
                a->search_key = 0;
                if (a->search_wlen < 30) a->search_w[a->search_wlen++] = ch;
            } else {
                static const char *const en_map[9] = { "1.,", "abc", "def", "ghi", "jkl", "mno", "pqrs", "tuv", "wxyz" };
                /* Hebrew keypad: 1:., 2:דהו 3:אבג 4:מםנן 5:יכלך 6:זחט 7:רשת 8:צץק 9:סעפף */
                static const uint16_t he_map[9][5] = {
                    { '.', ',', '1', 0, 0 },
                    { 0x05D3, 0x05D4, 0x05D5, 0, 0 },
                    { 0x05D0, 0x05D1, 0x05D2, 0, 0 },
                    { 0x05DE, 0x05DD, 0x05E0, 0x05DF, 0 },
                    { 0x05D9, 0x05DB, 0x05DA, 0x05DC, 0 },
                    { 0x05D6, 0x05D7, 0x05D8, 0, 0 },
                    { 0x05E8, 0x05E9, 0x05EA, 0, 0 },
                    { 0x05E6, 0x05E5, 0x05E7, 0, 0 },
                    { 0x05E1, 0x05E2, 0x05E4, 0x05E3, 0 }
                };
                int len = 0;
                if (a->search_mode == 0) {
                    while (len < 4 && he_map[d][len]) len++;
                } else {
                    while (en_map[d][len]) len++;
                }
                if (a->search_key == (uint8_t)key && a->search_wlen > 0) {
                    a->search_tap = (uint8_t)((a->search_tap + 1) % len);
                    a->search_w[a->search_wlen - 1] = (a->search_mode == 0) ? he_map[d][a->search_tap] : (uint16_t)en_map[d][a->search_tap];
                } else if (a->search_wlen < 30) {
                    a->search_key = (uint8_t)key;
                    a->search_tap = 0;
                    a->search_w[a->search_wlen++] = (a->search_mode == 0) ? he_map[d][0] : (uint16_t)en_map[d][0];
                }
            }
        }
        break;
    }
    default: break;
    }
    return 0;
}

/* ===================== window ===================== */

static void on_open(app_t *a, MMI_WIN_ID_T win) {
    a->win = win;
    FN_GUIWIN_SetStbState(win);
    FN_GUIWIN_SetSoftkeyDisplay(win, 2, 1);
    FN_GUIWIN_SetTitleDisplay(win, 1);
    MMI_STRING_T ls;
    k_memset(&ls, 0, sizeof(ls));
    FN_MMI_GetLabelTextByLang(0x40000019u, &ls);
    a->is_heb = (ls.wstr_ptr && ls.wstr_len > 0 && ls.wstr_ptr[0] >= 0x0590 && ls.wstr_ptr[0] <= 0x05FF) ? 1 : 0;

    settings_load(a);
    a->view = a->set.view;
    a->screen = SC_HOME;
    if (a->set.opening) {
        /* the previous attempt to open this book never finished: do not auto-open it again,
           and tell the user at which step it stopped (diagnosis without a device log) */
        uint8_t st = a->set.open_stage;
        a->set.opening = 0; a->set.open_stage = 0;
        a->set.last_book[0] = 0;
        settings_save(a);
        k_strlcpy(a->u8a, T("הספר האחרון לא נפתח בהצלחה ולא ייפתח אוטומטית. שלב: ",
                            "The last book did not open correctly and was not reopened. Step: "), sizeof(a->u8a));
        if (st >= 11 && st <= 18) {
            char sub[4]; sub[0] = '1'; sub[1] = '.'; sub[2] = (char)('0' + (st - 10)); sub[3] = 0;
            str_append(a->u8a, sizeof(a->u8a), sub);
        } else {
            str_append(a->u8a, sizeof(a->u8a), st == 1 ? T("1 מבנה הקובץ", "1 file structure") :
                                               st == 2 ? T("2 טעינת פרק", "2 chapter load") :
                                               st == 3 ? T("3 הצגת עמוד", "3 first page") : "?");
        }
        show_msg(a, T("שים לב", "Notice"), a->u8a, SC_HOME);
    } else if (a->set.last_book[0]) {
        start_open(a, a->set.last_book);   /* resume exactly where the reader stopped */
    }
    apply_backlight(a);
}

static void on_close(app_t *a) {
    if (a->set.opening && a->book_open) { a->set.opening = 0; a->set.open_stage = 0; }  /* opened fine, closed before first paint */
    close_book(a);
    browser_free(a);
    settings_save(a);
    os_free(a->fraw); a->fraw = NULL;
    FN_MMIDEFAULT_AllowTurnOffBackLight(1);
    a->magic = 0;
    os_free(a);
}

static uint32_t EpubWinProc(MMI_WIN_ID_T win, MMI_MESSAGE_ID_E msg, void *param) {
    (void)param;
    uint8_t key = (uint8_t)(msg & 0xFF);
    int is_key = ((msg & 0xFB00) == 0xFA00);
    if (is_key && key == KEY_RED) return 0;              /* hang-up/home always goes to the OS */

    app_t *a = (app_t *)FN_MMK_GetWinAddData(win);
    if (!a || a->magic != APP_MAGIC) return 0;

    switch (msg) {
        case MSG_OPEN_WINDOW: on_open(a, win); return 1;
        case MSG_FULL_PAINT:  on_paint(a); return 1;
        case MSG_GET_FOCUS:   apply_backlight(a); request_paint(a); return 1;
        case MSG_LOSE_FOCUS:
            if (a->book_open) book_save(a);
            if (a->set_dirty) { settings_save(a); a->set_dirty = 0; }
            FN_MMIDEFAULT_AllowTurnOffBackLight(1);
            return 1;
        case MSG_CLOSE_WINDOW: on_close(a); return 1;
        default: break;
    }
    if (is_key) {
        if (a->closing) return 1;
        if (handle_key(a, key, (msg & 0xFF00) == 0xFE00)) return 1;   /* window closed: ctx is gone */
        request_paint(a);
        return 1;
    }
    return 0;
}

static const MMI_WIN_TAB_ITEM_T epub_win_tab[3] = {
    { 0x0000F001u, (uint32_t)EpubWinProc },
    { 0x0000F002u, APP_WIN_ID },
    { 0x0000F030u, 0 }
};

void EpubReader_Open(void) {
    app_t *a = (app_t *)os_alloc(sizeof(app_t));
    if (!a) return;
    k_memset(a, 0, sizeof(*a));
    a->magic = APP_MAGIC;
    if (!FN_MMK_CreateWin(epub_win_tab, a)) os_free(a);
}

void EpubLabel_Fill(MMI_STRING_T *out) {
    /* main-menu label: "קורא קבצים" / "File Reader" */
    static const uint16_t heb_name[11] = { 0x05E7, 0x05D5, 0x05E8, 0x05D0, 0x0020, 0x05E7, 0x05D1, 0x05E6, 0x05D9, 0x05DD, 0 };
    static const uint16_t eng_name[12] = { 'F', 'i', 'l', 'e', ' ', 'R', 'e', 'a', 'd', 'e', 'r', 0 };
    MMI_STRING_T ls;
    k_memset(&ls, 0, sizeof(ls));
    FN_MMI_GetLabelTextByLang(0x40000019u, &ls);
    int heb = (ls.wstr_ptr && ls.wstr_len > 0 && ls.wstr_ptr[0] >= 0x0590 && ls.wstr_ptr[0] <= 0x05FF);
    out->wstr_ptr = (uint16_t *)(heb ? heb_name : eng_name);
    out->wstr_len = heb ? 10 : 11;
    out->is_ucs2 = 0;
}
