/*
 * Israel Maps — real ILMP vector map viewer for MOCOR (UMS9117), 240x320.
 *
 * Data: israel.map (ILMP v1).  Sections 1/2/3/4/6/7 are tile pyramids:
 *   sec1 5.0 deg   sec2 0.5 deg   sec7 0.125 deg
 *   sec3 0.0625    sec6 0.015625  sec4 0.008
 *
 * Tile record: { vint nStr, nStr x {vint len, utf8}, vint nFeat,
 *                nFeat x {u8 type,u8 sub,u8 flags,[vint name],[vint ref],
 *                         vint nPts, nPts x (vint dx, vint dy)} }
 * Coordinates are zig-zag deltas in units of `quant` * 1e-6 degrees.
 *
 * The densest tiles hold >40k points (168 KB of int16 pairs), far more than
 * is sane to keep in RAM on this phone, so the tile is decoded twice:
 *   pass 0 - areas, buildings, lines, place labels (in stream order)
 *   pass 1 - roads, drawn on top
 * Points are streamed into a fixed 512-point buffer, so memory stays flat.
 *
 * Design rules: no .data/.bss (state lives in the heap ctx), byte-only
 * unaligned reads, key handlers only update state + PostMsg(FULL_PAINT).
 */
#include "../epub_reader_v2/mocor_api.h"

#define APP_MAGIC   0x4D415053u /* "MAPS" */
#define WIN_ID_MAPS 0x00330079u

#ifndef INIT_ZOOM
#define INIT_ZOOM   7
#endif

#define LCD_W       240
#define LCD_H       320
#define HDR_Y       18
#define HDR_H       22
#define MAP_Y0      (HDR_Y + HDR_H)   /* 40 */
#define MAP_Y1      296
#define MAP_CY      ((MAP_Y0 + MAP_Y1) / 2)
#define SK_Y        296

#define POLY_MAX    512
#define MAXSTR      512
#define SPOOL_CAP   6144
#define MAXLBL      256
#define LPOOL_CAP   4096
#define RBUF_SZ     4096
#define MAXFILES    12
#define PATH_W      64          /* wchars per stored path, incl. NUL */
#define LIST_ROWS   9
#define ROW_H       28

#define MODE_LIST   0
#define MODE_MAP    1
#define MODE_MSG    2
#define MSGT_NOCARD   1          /* no memory card / drive not readable */
#define MSGT_NOFILES  2          /* card present, no *.map file */
#define MSGT_BADFILE  3          /* chosen file is not a valid ILMP map */

#define RGB(r,g,b)  ((uint16_t)((((r)&0xF8)<<8)|(((g)&0xFC)<<3)|((b)&0xF8)>>3))

typedef struct { uint8_t id; uint32_t off, len; } ilmp_sec_t;

typedef struct {
    int32_t  oLat, oLon, tile;
    uint16_t cols, rows;
    uint8_t  quant, valid;
} sechdr_t;

typedef struct {
    uint32_t magic, win;
    void    *fb;
    uint32_t stride, lw, lh;
    uint8_t  bpp32, loaded, nsec, zoom;
    int32_t  cx, cy;                 /* view centre, 1e-6 deg */
    int32_t  kx, ky, sh;
    uint32_t fsize;
    SFS_HANDLE fh;
    ilmp_sec_t sec[8];
    sechdr_t   si[8];

    /* sequential tile reader */
    uint32_t rpos, limit, bpos, blen;
    int32_t  tlat, tlon;
    int32_t  quant;
    uint8_t  rbuf[RBUF_SZ];

    /* per-tile string pool */
    uint16_t soff[MAXSTR];
    uint8_t  spool[SPOOL_CAP];
    uint32_t spool_len, nstr;

    /* decoded points of the current feature */
    int32_t  poly[POLY_MAX * 2];
    uint32_t npoly;

    /* scanline edge table for fill_poly, 16.16 fixed point.  Keeping it in the
     * context avoids both a huge stack frame and a division per edge per
     * scanline (which made deep zoom take seconds). */
    struct { int32_t y0, y1, x0, x1; } edge[POLY_MAX];

    /* labels (screen space, text copied out of the tile pool) */
    uint16_t nlabels;
    struct { int16_t x, y; uint16_t off, len; uint8_t prio; } lbl[MAXLBL];
    uint8_t  lpool[LPOOL_CAP];
    uint32_t lpool_len;

    /* map-file chooser (memory card) */
    uint8_t  mode, nfiles, sel, top;     /* mode: MODE_LIST / MODE_MAP / MODE_MSG */
    uint8_t  msg, card;                  /* msg: MSG_* text; card: a drive answered */
    uint16_t cur_file;                   /* index of the loaded file, 0xFFFF = none */
    uint16_t path[MAXFILES][PATH_W];
    SFS_FIND_DATA_T fd;

    uint8_t  room[((LCD_W / 4) * ((MAP_Y1 - MAP_Y0) / 4) + 7) / 8];
    int32_t  xs[160];
    uint16_t wbuf[80];
} maps_t;

/* ---------------------------------------------------------------- tables */
/* Colours and layer order are taken from the original Java renderer
 * (israel_maps/render.py, which is the reference implementation). */
static const uint32_t AREA_COL[5] = {
    15457256u, 11193263u, 13495216u, 11391390u, 11195359u
}; /* 25, 26, 21, 22, 20 */
static const uint32_t COL_BUILD   = 14274761u;  /* 0xD9D3C9  type 23     */
static const uint32_t COL_BUILD_E = 11578532u;  /* 0xB0ACA4              */
static const uint32_t COL_LINE    = 10263190u;  /* 0x9C9A96  types 11-19,23,24,27-31 */
static const uint32_t ROAD_FILL[10] = {
    15241890u, 16364188u, 16570020u, 16251583u, 16777215u,
    16777215u, 15592941u, 16777215u, 12159566u, 15302766u
};
static const uint32_t ROAD_EDGE[10] = {
    12734059u, 13137754u, 12094028u, 10395740u, 11774626u,
    11774626u, 11774626u, 12432813u, 12159566u, 15302766u
};
static const uint8_t ROAD_W[13][10] = {
    { 2,1,1,0,0,0,0,0,0,0 },
    { 2,2,1,0,0,0,0,0,0,0 },
    { 2,2,1,1,0,0,0,0,0,0 },
    { 2,2,2,1,1,0,0,0,0,0 },
    { 3,2,2,1,1,0,0,0,0,0 },
    { 3,3,2,2,1,1,1,0,0,0 },
    { 4,4,3,3,2,1,1,1,0,0 },
    { 5,5,4,4,3,2,2,1,1,0 },
    { 6,6,5,5,4,3,3,1,1,0 },
    { 8,8,7,6,5,4,4,2,1,1 },
    { 10,10,9,8,7,6,5,3,2,1 },
    { 13,13,12,11,10,9,7,4,2,2 },
    { 18,18,16,15,14,12,10,6,3,2 }
};
/* Zoom ladder.  Only sections 1/2/3/4 are dense general-purpose tile layers
 * (5 deg, 0.5 deg, 0.0625 deg, 0.008 deg); 6 and 7 hold just a few overlay
 * features, so they are not used here.  UPP is map units (1e-6 deg) per
 * screen pixel; the values keep one tile between 240 and 1000 px wide. */
static const uint16_t UPP[13] = {
    20833, 10417, 2083, 1042, 521, 260, 130, 33, 24, 17, 12, 9, 7
};
static const uint8_t ZSEC[13] = { 1,1,2,2,2,3,3,4,4,4,4,4,4 };

#define COL_LAND    RGB(246,244,236)
#define COL_HDR     RGB(27,77,58)
#define COL_HDR2    RGB(20,60,45)
#define COL_WHITE   RGB(255,255,255)
#define COL_TEXT    RGB(24,36,30)
#define COL_DOT     RGB(180,40,40)

/* ---------------------------------------------------------------- helpers */
static void *m_alloc(uint32_t sz) { return FN_SCI_ALLOCA(sz, "maps.c", 1); }
static void  m_free(void *p)      { if (p) FN_SCI_FREE(p, "maps.c", 1); }

static void m_memset(void *d, uint8_t v, uint32_t n) {
    volatile uint8_t *p = (volatile uint8_t *)d;
    while (n--) *p++ = v;
}

/* Byte-wise readers.  The ILMP section table uses 9-byte entries and the row
 * index 10-byte entries, so multi-byte fields are frequently unaligned; the
 * device runs with SCTLR.A=1, where an unaligned ldrh/ldr faults.  The
 * volatile qualifier stops GCC from folding the byte loads into one. */
static uint16_t be16(const uint8_t *p) {
    const volatile uint8_t *v = p;
    return (uint16_t)(((uint16_t)v[0] << 8) | v[1]);
}
static uint32_t be32(const uint8_t *p) {
    const volatile uint8_t *v = p;
    return ((uint32_t)v[0] << 24) | ((uint32_t)v[1] << 16) |
           ((uint32_t)v[2] << 8) | v[3];
}

static int32_t iabs32(int32_t v) { return v < 0 ? -v : v; }

static uint16_t rgb565(uint32_t c) {
    return (uint16_t)((((c >> 16) & 0xF8) << 8) | (((c >> 8) & 0xFC) << 3) | ((c & 0xF8) >> 3));
}

/* ---------------------------------------------------------------- framebuf */
static int get_fb(maps_t *a) {
    uint32_t s = 0, w = 0, h = 0;
    void *fb = NULL;
    if (!FN_GUILCD_GetLayerInfo(LCD_DEV_MAIN, &s, &w, &h, &fb)) return 0;
    if (!fb || w < LCD_W || h < LCD_H || s < w) return 0;
    uint32_t fmt = FN_GUILCD_GetPixelFormat(LCD_DEV_MAIN);
    a->fb = fb; a->stride = s; a->lw = w; a->lh = h;
    a->bpp32 = (fmt == 0 || fmt == 9) ? 1 : 0;
    return 1;
}

static uint32_t c32_of(uint16_t c) {
    uint32_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
    return 0xFF000000u | (((r << 3) | (r >> 2)) << 16) |
           (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
}

static void fill_rect(maps_t *a, int x, int y, int w, int h, uint16_t c) {
    if (!a->fb) return;
    if (x < 0) { w += x; x = 0; }
    if (y < MAP_Y0) { h -= (MAP_Y0 - y); y = MAP_Y0; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > MAP_Y1) h = MAP_Y1 - y;
    if (w <= 0 || h <= 0) return;
    if (a->bpp32) {
        uint32_t c32 = c32_of(c);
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

/* bar fill that may touch the header/softkey area */
static void fill_bar(maps_t *a, int x, int y, int w, int h, uint16_t c) {
    if (!a->fb) return;
    if (x < 0) { w += x; x = 0; }
    if (y < HDR_Y) { h -= (HDR_Y - y); y = HDR_Y; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > LCD_H) h = LCD_H - y;
    if (w <= 0 || h <= 0) return;
    if (a->bpp32) {
        uint32_t c32 = c32_of(c);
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

/* Liang-Barsky clip of a segment to the map viewport.  Coordinates can be
 * millions of pixels off-screen, so the intersection parameters are kept in
 * 16.16 fixed point and the products in 64-bit. */
static int clip_seg(int32_t *x0, int32_t *y0, int32_t *x1, int32_t *y1) {
    const int32_t xmin = 0, xmax = LCD_W - 1;
    const int32_t ymin = MAP_Y0, ymax = MAP_Y1 - 1;
    int64_t dx = (int64_t)*x1 - *x0, dy = (int64_t)*y1 - *y0;
    int64_t t0 = 0, t1 = 65536;
    int64_t p[4], q[4];
    p[0] = -dx; q[0] = (int64_t)*x0 - xmin;
    p[1] =  dx; q[1] = xmax - (int64_t)*x0;
    p[2] = -dy; q[2] = (int64_t)*y0 - ymin;
    p[3] =  dy; q[3] = ymax - (int64_t)*y0;
    for (int i = 0; i < 4; i++) {
        if (p[i] == 0) {
            if (q[i] < 0) return 0;
            continue;
        }
        int64_t t = (q[i] * 65536) / p[i];
        if (p[i] < 0) {
            if (t > t1) return 0;
            if (t > t0) t0 = t;
        } else {
            if (t < t0) return 0;
            if (t < t1) t1 = t;
        }
    }
    int32_t nx0 = (int32_t)(*x0 + (int32_t)((dx * t0) >> 16));
    int32_t ny0 = (int32_t)(*y0 + (int32_t)((dy * t0) >> 16));
    int32_t nx1 = (int32_t)(*x0 + (int32_t)((dx * t1) >> 16));
    int32_t ny1 = (int32_t)(*y0 + (int32_t)((dy * t1) >> 16));
    *x0 = nx0; *y0 = ny0; *x1 = nx1; *y1 = ny1;
    return 1;
}

/* thick line; w is the brush size */
static void draw_line(maps_t *a, int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                      int w, uint16_t c) {
    if (!clip_seg(&x0, &y0, &x1, &y1)) return;
    int32_t dx = iabs32(x1 - x0), dy = iabs32(y1 - y0);
    int32_t sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int32_t err = dx - dy;
    int vert = dy > dx;
    int hw = w >> 1;
    if (w < 1) w = 1;
    for (;;) {
        if (vert) fill_rect(a, x0 - hw, y0, w, 1, c);
        else      fill_rect(a, x0, y0 - hw, 1, w, c);
        if (x0 == x1 && y0 == y1) break;
        int32_t e2 = err << 1;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx)  { err += dx; y0 += sy; }
    }
}

static void draw_poly(maps_t *a, const int32_t *p, int n, int w, uint16_t c) {
    if (n < 2) return;
    for (int i = 0; i + 1 < n; i++)
        draw_line(a, p[2*i], p[2*i+1], p[2*i+2], p[2*i+3], w, c);
}

static void fill_poly(maps_t *a, const int32_t *p, int n, uint16_t c) {
    if (n < 3) return;
    int32_t ymin = p[1], ymax = p[1];
    for (int i = 1; i < n; i++) {
        int32_t y = p[2*i+1];
        if (y < ymin) ymin = y;
        if (y > ymax) ymax = y;
    }
    if (ymin < MAP_Y0) ymin = MAP_Y0;
    if (ymax >= MAP_Y1) ymax = MAP_Y1 - 1;
    if (ymin > ymax) return;

    /* Build the edge table once.  Coordinates far off-screen only ever clamp
     * to the viewport, so cap them before the 16.16 shift. */
    int ne = 0;
    for (int i = 0; i < n && ne < POLY_MAX; i++) {
        int j = (i + 1 == n) ? 0 : i + 1;
        int32_t y0 = p[2*i+1], y1 = p[2*j+1];
        if (y0 == y1) continue;
        int32_t x0 = p[2*i], x1 = p[2*j];
        if (y0 > y1) {
            int32_t t = y0; y0 = y1; y1 = t;
            t = x0; x0 = x1; x1 = t;
        }
        if (x0 < -20000) x0 = -20000;
        if (x0 >  20000) x0 =  20000;
        if (x1 < -20000) x1 = -20000;
        if (x1 >  20000) x1 =  20000;
        a->edge[ne].y0 = y0;
        a->edge[ne].y1 = y1;
        a->edge[ne].x0 = x0;
        a->edge[ne].x1 = x1;
        ne++;
    }
    if (ne < 2) return;

    for (int32_t y = ymin; y <= ymax; y++) {
        int cnt = 0;
        for (int e = 0; e < ne; e++) {
            int32_t y0 = a->edge[e].y0, y1 = a->edge[e].y1;
            if (y < y0 || y >= y1) continue;
            int32_t x = a->edge[e].x0 + (int32_t)(((int64_t)(a->edge[e].x1 - a->edge[e].x0) * (y - y0)) / (y1 - y0));
            if (cnt < 160) a->xs[cnt++] = x;
        }
        if (cnt < 2) continue;
        for (int i = 1; i < cnt; i++) {         /* insertion sort */
            int32_t v = a->xs[i], k = i - 1;
            while (k >= 0 && a->xs[k] > v) { a->xs[k+1] = a->xs[k]; k--; }
            a->xs[k+1] = v;
        }
        for (int i = 0; i + 1 < cnt; i += 2) {
            int32_t xa = a->xs[i], xb = a->xs[i+1];
            if (xb > xa) fill_rect(a, xa, y, xb - xa + 1, 1, c);
        }
    }
}

/* ---------------------------------------------------------------- text */
static void draw_wstr(int x, int y, int w, int h, const uint16_t *ws, uint16_t len,
                      uint16_t col, uint32_t font, uint32_t align) {
    if (!ws || !len || w <= 0 || h <= 0) return;
    GUI_RECT_T r = { (int16_t)x, (int16_t)y, (int16_t)(x + w - 1), (int16_t)(y + h - 1) };
    MMI_STRING_T ms = { (uint16_t *)ws, len, 0 };
    GUISTR_STYLE_T st;
    m_memset(&st, 0, sizeof(st));
    FN_GUISTR_STYLE_Init(&st, align, font, col);
    FN_GUISTR_DrawTextInRect(LCD_DEV_MAIN, &r, &r, &ms, &st, GUISTR_STATE_STD, -1);
}

static void draw_ascii(maps_t *a, int x, int y, int w, int h, const char *s,
                       uint16_t col, uint32_t font, uint32_t align) {
    int n = 0;
    while (s[n] && n < 78) { a->wbuf[n] = (uint8_t)s[n]; n++; }
    draw_wstr(x, y, w, h, a->wbuf, (uint16_t)n, col, font, align);
}

static int utf8_to_utf16(const uint8_t *s, int len, uint16_t *out, int max) {
    int n = 0, i = 0;
    while (i < len && s[i] && n < max) {
        uint8_t c = s[i++];
        uint32_t cp;
        if (c < 0x80) cp = c;
        else if ((c & 0xE0) == 0xC0 && i < len) cp = ((uint32_t)(c & 0x1F) << 6) | (s[i++] & 0x3F);
        else if ((c & 0xF0) == 0xE0 && i + 1 < len) {
            cp = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(s[i] & 0x3F) << 6) | (s[i+1] & 0x3F);
            i += 2;
        } else if ((c & 0xF8) == 0xF0 && i + 2 < len) {
            cp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[i] & 0x3F) << 12) |
                 ((uint32_t)(s[i+1] & 0x3F) << 6) | (s[i+2] & 0x3F);
            i += 3;
        } else cp = '?';
        if (cp >= 0x10000) cp = '?';
        out[n++] = (uint16_t)cp;
    }
    return n;
}

/* ---------------------------------------------------------------- file io */
static int pread(maps_t *a, uint32_t off, void *dst, uint32_t n) {
    uint32_t got = 0;
    if (!a->fh) return 0;
    if (FN_SFS_SetFilePointer(a->fh, (int64_t)off, SFS_SEEK_BEGIN) != 0) return 0;
    if (FN_SFS_ReadFile(a->fh, dst, n, &got, NULL) != 0) return 0;
    return got == n;
}

static int r_fill(maps_t *a) {
    uint32_t got = 0, want;
    if (a->rpos >= a->limit) return 0;
    want = a->limit - a->rpos;
    if (want > RBUF_SZ) want = RBUF_SZ;
    if (FN_SFS_SetFilePointer(a->fh, (int64_t)a->rpos, SFS_SEEK_BEGIN) != 0) return 0;
    if (FN_SFS_ReadFile(a->fh, a->rbuf, want, &got, NULL) != 0 || got == 0) return 0;
    a->bpos = 0; a->blen = got;
    return 1;
}

static int r_u8(maps_t *a) {
    if (a->bpos >= a->blen) {
        if (!r_fill(a)) return -1;
    }
    a->rpos++;
    return a->rbuf[a->bpos++];
}

static uint32_t r_vint(maps_t *a) {
    uint32_t v = 0;
    int sh = 0, b;
    do {
        b = r_u8(a);
        if (b < 0) return v;
        v |= (uint32_t)(b & 0x7F) << sh;
        sh += 7;
        if (sh > 28) break;
    } while (b & 0x80);
    return v;
}

static int32_t r_zz(maps_t *a) {
    uint32_t v = r_vint(a);
    return (int32_t)((v >> 1) ^ (uint32_t)(-(int32_t)(v & 1)));
}

static void r_skip(maps_t *a, uint32_t n) {
    uint32_t avail = a->blen - a->bpos;
    if (n <= avail) { a->bpos += n; a->rpos += n; }
    else { a->rpos += n; a->bpos = a->blen = 0; }
}

static void skip_points(maps_t *a, uint32_t npts) {
    uint32_t n = npts * 2u;
    while (n--) (void)r_vint(a);
}

static uint32_t sec_off(maps_t *a, int sid) {
    for (int i = 0; i < a->nsec; i++)
        if (a->sec[i].id == sid) return a->sec[i].off;
    return 0;
}

/* ---------------------------------------------------------------- ilmp */
static void close_map(maps_t *a) {
    if (a->fh) { FN_SFS_CloseFile(a->fh); a->fh = 0; }
    a->loaded = 0;
    a->nsec = 0;
    for (int i = 0; i < 8; i++) a->si[i].valid = 0;
}

/* Opens and validates an ILMP file.  On any failure nothing stays open. */
static void set_scale(maps_t *a);

static int load_ilmp(maps_t *a, const uint16_t *path) {
    close_map(a);
    a->fh = FN_SFS_CreateFile(path, SFS_MODE_READ_EXIST, 0, 0);
    if (!a->fh) return 0;

    uint32_t fsize = 0;
    uint8_t h[80];
    if (FN_SFS_GetFileSize(a->fh, &fsize) != 0 || fsize < 80 || !pread(a, 0, h, 80) ||
        h[0] != 'I' || h[1] != 'L' || h[2] != 'M' || h[3] != 'P' || h[7] == 0) {
        close_map(a);
        return 0;
    }
    a->fsize = fsize;
    a->nsec = h[7];
    if (a->nsec > 8) a->nsec = 8;
    for (int i = 0; i < a->nsec; i++) {
        const uint8_t *e = h + 8 + i * 9;
        a->sec[i].id  = e[0];
        a->sec[i].off = be32(e + 1);
        a->sec[i].len = be32(e + 5);
        if (a->sec[i].off >= fsize) { close_map(a); return 0; }   /* truncated copy */
        if (a->sec[i].id < 8) a->si[a->sec[i].id].valid = 0;
    }
    a->loaded = 1;
    return 1;
}

/* ---------------------------------------------------------------- map files */
static int w_ends_map(const uint16_t *n) {
    int l = 0;
    while (n[l]) l++;
    if (l < 5) return 0;
    const uint16_t *e = n + l - 4;
    return e[0] == '.' && (e[1] | 0x20) == 'm' && (e[2] | 0x20) == 'a' && (e[3] | 0x20) == 'p';
}

static int w_is(const uint16_t *a, const char *b) {          /* case-insensitive ASCII compare */
    while (*a && *b) {
        uint16_t x = *a++, y = (uint8_t)*b++;
        if (x >= 'A' && x <= 'Z') x |= 0x20;
        if (y >= 'A' && y <= 'Z') y |= 0x20;
        if (x != y) return 0;
    }
    return *a == 0 && *b == 0;
}

/* dir: ASCII path ending in a backslash */
static void scan_dir(maps_t *a, const char *dir) {
    uint16_t pat[24];
    int dl = 0;
    while (dir[dl] && dl < 18) { pat[dl] = (uint8_t)dir[dl]; dl++; }
    pat[dl] = '*'; pat[dl + 1] = 0;
    SFS_HANDLE fh = FN_SFS_FindFirstFile(pat, &a->fd);
    if (!fh) return;
    a->card = 1;
    do {
        a->fd.name[255] = 0;
        const uint16_t *n = a->fd.name;
        if ((a->fd.attr & SFS_ATTR_DIR) || !w_ends_map(n) || a->fd.length < 80) continue;
        int nl = 0;
        while (n[nl]) nl++;
        if (dl + nl + 1 > PATH_W) continue;               /* path too long for the table */
        if (a->nfiles >= MAXFILES) break;
        uint16_t *p = a->path[a->nfiles];
        for (int i = 0; i < dl; i++) p[i] = (uint8_t)dir[i];
        for (int i = 0; i <= nl; i++) p[dl + i] = n[i];
        /* israel.map (the original default) is listed first */
        if (w_is(n, "israel.map") && a->nfiles > 0) {
            uint16_t t[PATH_W];
            for (int i = 0; i < PATH_W; i++) t[i] = p[i];
            for (int k = a->nfiles; k > 0; k--)
                for (int i = 0; i < PATH_W; i++) a->path[k][i] = a->path[k - 1][i];
            for (int i = 0; i < PATH_W; i++) a->path[0][i] = t[i];
        }
        a->nfiles++;
    } while (FN_SFS_FindNextFile(fh, &a->fd) == 0);
    FN_SFS_FindClose(fh);
}

static void scan_maps(maps_t *a) {
    a->nfiles = 0; a->card = 0; a->sel = 0; a->top = 0;
    scan_dir(a, "E:\\");
    scan_dir(a, "E:\\maps\\");
    scan_dir(a, "E:\\Downloads\\");
    scan_dir(a, "D:\\");
    scan_dir(a, "D:\\maps\\");
    scan_dir(a, "D:\\Downloads\\");
}

static void show_msg(maps_t *a, uint8_t m) { a->mode = MODE_MSG; a->msg = m; }

/* Open file idx; on failure fall back to the chooser (or a message). */
static void open_map(maps_t *a, int idx) {
    if (idx < 0 || idx >= a->nfiles) return;
    if (load_ilmp(a, a->path[idx])) {
        a->cur_file = (uint16_t)idx;
        a->mode = MODE_MAP;
        a->zoom = INIT_ZOOM;
        a->cx = 34781800; a->cy = 32085300;
        set_scale(a);
        return;
    }
    a->cur_file = 0xFFFF;
    show_msg(a, MSGT_BADFILE);
}

static void start(maps_t *a) {
    close_map(a);
    a->cur_file = 0xFFFF;
    scan_maps(a);
    if (a->nfiles == 0) show_msg(a, a->card ? MSGT_NOFILES : MSGT_NOCARD);
    else if (a->nfiles == 1) open_map(a, 0);
    else a->mode = MODE_LIST;
}

/* ---------------------------------------------------------------- decode */
static int type_visible(int type, int z) {
    if (type >= 1 && type <= 10) return ROAD_W[z][type - 1] != 0;
    if (type >= 11 && type <= 13) return 1;             /* rail + streams */
    if (type >= 20 && type <= 26) return 1;             /* land areas, water */
    if (type == 23) return 1;                           /* buildings */
    if (type == 30) return 1;                           /* place label */
    if (type == 31) return z >= 8;                      /* POI dot */
    return 0;
}

static uint32_t area_color(int type) {
    switch (type) {
        case 25: return AREA_COL[0];
        case 26: return AREA_COL[1];
        case 21: return AREA_COL[2];
        case 22: return AREA_COL[3];
        default: return AREA_COL[4];   /* 20 = water */
    }
}

static int32_t proj_x(maps_t *a, int32_t lon) {
    return (int32_t)(((int64_t)(lon - a->cx) * a->kx) >> a->sh) + LCD_W / 2;
}
static int32_t proj_y(maps_t *a, int32_t lat) {
    /* screen y grows southwards: larger latitude -> smaller y */
    return MAP_CY - (int32_t)(((int64_t)(lat - a->cy) * a->ky) >> a->sh);
}

static int16_t clamp16(int32_t v) {
    if (v < -2048) return -2048;
    if (v > 2047) return 2047;
    return (int16_t)v;
}

/* read npts deltas into a->poly (screen space), striding when too long.
 * Geometry that falls completely outside the map viewport is discarded so the
 * (expensive) scanline fill never runs for it. */
static void poly_read(maps_t *a, uint32_t npts) {
    uint32_t stride = 1, cnt = 0, next = 0;
    int32_t x = 0, y = 0;
    int32_t bx0 = 0x7FFFFFFF, bx1 = -0x7FFFFFFF, by0 = 0x7FFFFFFF, by1 = -0x7FFFFFFF;
    if (npts > POLY_MAX) stride = (npts + POLY_MAX - 1) / POLY_MAX;
    for (uint32_t i = 0; i < npts; i++) {
        x += r_zz(a);
        y += r_zz(a);
        if (i == next || i + 1 == npts) {
            if (i == next) next += stride;
            if (cnt < POLY_MAX) {
                int32_t px = proj_x(a, a->tlon + x * a->quant);
                int32_t py = proj_y(a, a->tlat + y * a->quant);
                if (px < bx0) bx0 = px;
                if (px > bx1) bx1 = px;
                if (py < by0) by0 = py;
                if (py > by1) by1 = py;
                a->poly[2*cnt]     = px;
                a->poly[2*cnt + 1] = py;
                cnt++;
            }
        }
    }
    /* margin of 2 px keeps thick strokes that straddle the border */
    if (bx1 < -2 || bx0 > LCD_W + 2 || by1 < MAP_Y0 - 2 || by0 > MAP_Y1 + 2) cnt = 0;
    a->npoly = cnt;
}

static void add_label(maps_t *a, int32_t px, int32_t py, int nameIdx, int sub) {
    if (nameIdx < 0 || (uint32_t)nameIdx >= a->nstr) return;
    uint16_t off = a->soff[nameIdx];
    if (off == 0xFFFF) return;
    if (px < -24 || px > LCD_W + 24 || py < MAP_Y0 - 24 || py > MAP_Y1 + 24) return;
    if (a->nlabels >= MAXLBL) return;
    const uint8_t *s = &a->spool[off];
    int len = 0;
    while (s[len] && len < 96) len++;
    if (!len || a->lpool_len + (uint32_t)len > LPOOL_CAP) return;
    uint32_t dst = a->lpool_len;
    for (int i = 0; i < len; i++) a->lpool[dst + (uint32_t)i] = s[i];
    a->lpool_len += (uint32_t)len;
    a->lbl[a->nlabels].x = clamp16(px);
    a->lbl[a->nlabels].y = clamp16(py);
    a->lbl[a->nlabels].off = (uint16_t)dst;
    a->lbl[a->nlabels].len = (uint16_t)len;
    a->lbl[a->nlabels].prio = (uint8_t)(sub & 7);
    a->nlabels++;
}

static int tile_open(maps_t *a, int sid, int r, int c) {
    if (sid < 1 || sid > 7) return 0;
    uint32_t base = sec_off(a, sid);
    if (!base) return 0;
    sechdr_t *h = &a->si[sid];
    if (!h->valid) {
        uint8_t b[17];
        if (!pread(a, base, b, 17)) return 0;
        h->oLat = (int32_t)be32(b);
        h->oLon = (int32_t)be32(b + 4);
        h->tile = (int32_t)be32(b + 8);
        h->cols = be16(b + 12);
        h->rows = be16(b + 14);
        h->quant = b[16];
        h->valid = 1;
    }
    if (r < 0 || c < 0 || r >= (int)h->rows || c >= (int)h->cols) return 0;

    uint8_t re[6];
    if (!pread(a, base + 17u + (uint32_t)r * 6u, re, 6)) return 0;
    int32_t roff = (int32_t)be32(re);
    uint16_t rcnt = be16(re + 4);
    if (!rcnt) return 0;

    int lo = 0, hi = (int)rcnt - 1, found = 0;
    uint32_t pos = 0, len = 0;
    while (lo <= hi) {
        int mid = (lo + hi) >> 1;
        uint8_t e[10];
        if (!pread(a, base + (uint32_t)roff + (uint32_t)mid * 10u, e, 10)) return 0;
        uint16_t col = be16(e);
        if (col < (uint16_t)c) lo = mid + 1;
        else if (col > (uint16_t)c) hi = mid - 1;
        else { pos = be32(e + 2); len = be32(e + 6); found = 1; break; }
    }
    if (!found || !len) return 0;

    a->rpos = base + pos;
    a->limit = a->rpos + len;
    a->bpos = a->blen = 0;
    a->tlat = h->oLat + (int32_t)r * h->tile;
    a->tlon = h->oLon + (int32_t)c * h->tile;
    a->quant = h->quant;
    return 1;
}

/* mode 0 = water only, 1 = land areas / buildings / lines / labels,
 * 2 = roads.  Water has to be painted before the land polygons that sit on
 * top of it, and roads on top of every tile, so the tile is walked once per
 * layer instead of relying on the order inside the tile stream. */
#define MODE_WATER 0
#define MODE_LAND  1
#define MODE_ROADS 2

static int decode_tile(maps_t *a, int sid, int r, int c, int mode) {
    if (!tile_open(a, sid, r, c)) return 0;
    int z = a->zoom;
    int roads = (mode == MODE_ROADS);
    a->spool_len = 0;
    a->nstr = 0;

    uint32_t nstr = r_vint(a);
    for (uint32_t i = 0; i < nstr; i++) {
        uint32_t ln = r_vint(a);
        if (!roads && i < MAXSTR && a->spool_len + ln + 1u <= SPOOL_CAP) {
            a->soff[i] = (uint16_t)a->spool_len;
            for (uint32_t k = 0; k < ln; k++) {
                int b = r_u8(a);
                a->spool[a->spool_len++] = (uint8_t)(b < 0 ? 0 : b);
            }
            a->spool[a->spool_len++] = 0;
        } else {
            if (!roads && i < MAXSTR) a->soff[i] = 0xFFFF;
            r_skip(a, ln);
        }
    }
    a->nstr = nstr < MAXSTR ? nstr : MAXSTR;

    uint32_t nf = r_vint(a);
    if (nf > 200000u) return 0;

    for (uint32_t f = 0; f < nf; f++) {
        int type = r_u8(a);
        int sub  = r_u8(a);
        int fl   = r_u8(a);
        if (type < 0 || sub < 0 || fl < 0) break;
        int nameIdx = -1;
        if (fl & 1) nameIdx = (int)r_vint(a);
        if (fl & 2) (void)r_vint(a);
        uint32_t npts = r_vint(a);
        if (npts > 200000u) break;

        if (mode == MODE_ROADS) {
            if (type >= 1 && type <= 10) {
                int cls = type - 1;
                int w = ROAD_W[z][cls];
                if (!w || !type_visible(type, z)) { skip_points(a, npts); continue; }
                poly_read(a, npts);
                if (a->npoly >= 2) {
                    draw_poly(a, a->poly, (int)a->npoly, w + 1, rgb565(ROAD_EDGE[cls]));
                    draw_poly(a, a->poly, (int)a->npoly, w, rgb565(ROAD_FILL[cls]));
                }
            } else skip_points(a, npts);
            continue;
        }

        if (mode == MODE_WATER) {
            if (type == 20 || type == 14 || type == 15) {
                poly_read(a, npts);
                if (a->npoly >= 3) fill_poly(a, a->poly, (int)a->npoly, rgb565(area_color(type)));
            } else skip_points(a, npts);
            continue;
        }

        if (!type_visible(type, z)) { skip_points(a, npts); continue; }

        if (type == 21 || type == 22 || type == 25 || type == 26) {
            poly_read(a, npts);
            if (a->npoly >= 3) fill_poly(a, a->poly, (int)a->npoly, rgb565(area_color(type)));
        } else if (type == 23) {
            poly_read(a, npts);
            if (a->npoly >= 3) {
                fill_poly(a, a->poly, (int)a->npoly, rgb565(COL_BUILD));
                draw_poly(a, a->poly, (int)a->npoly, 1, rgb565(COL_BUILD_E));
            }
        } else if (type == 30) {
            int32_t px = 0, py = 0;
            if (npts) {
                int32_t x = r_zz(a), y = r_zz(a);
                for (uint32_t i = 1; i < npts; i++) { (void)r_zz(a); (void)r_zz(a); }
                px = proj_x(a, a->tlon + x * a->quant);
                py = proj_y(a, a->tlat + y * a->quant);
            }
            add_label(a, px, py, nameIdx, sub);
        } else if (type == 31) {
            if (npts) {
                int32_t x = r_zz(a), y = r_zz(a);
                for (uint32_t i = 1; i < npts; i++) { (void)r_zz(a); (void)r_zz(a); }
                int32_t px = proj_x(a, a->tlon + x * a->quant);
                int32_t py = proj_y(a, a->tlat + y * a->quant);
                fill_rect(a, px - 1, py - 1, 3, 3, rgb565(0x5A5A5A));
            }
        } else {
            /* rail (11), streams (12/13) and the remaining line types */
            poly_read(a, npts);
            if (a->npoly >= 2) {
                uint32_t lc = (type == 11) ? 9079434u
                            : (type == 12 || type == 13) ? 8368854u : COL_LINE;
                draw_poly(a, a->poly, (int)a->npoly, 1, rgb565(lc));
            }
        }
    }
    return 1;
}

/* ---------------------------------------------------------------- labels */
#define ROOM_W (LCD_W / 4)
#define ROOM_H ((MAP_Y1 - MAP_Y0) / 4)
static int room_take(maps_t *a, int x, int y, int w, int h) {
    int x0 = x / 4, y0 = (y - MAP_Y0) / 4;
    int x1 = (x + w) / 4, y1 = (y + h) / 4;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= ROOM_W) x1 = ROOM_W - 1;
    if (y1 >= ROOM_H) y1 = ROOM_H - 1;
    if (x1 < x0 || y1 < y0) return 0;
    for (int yy = y0; yy <= y1; yy++)
        for (int xx = x0; xx <= x1; xx++) {
            uint32_t bit = (uint32_t)yy * ROOM_W + xx;
            if (a->room[bit >> 3] & (1u << (bit & 7))) return 0;
        }
    for (int yy = y0; yy <= y1; yy++)
        for (int xx = x0; xx <= x1; xx++) {
            uint32_t bit = (uint32_t)yy * ROOM_W + xx;
            a->room[bit >> 3] |= (uint8_t)(1u << (bit & 7));
        }
    return 1;
}

static void draw_labels(maps_t *a) {
    int z = a->zoom;
    m_memset(a->room, 0, sizeof(a->room));
    for (int pass = 0; pass < 5; pass++) {
        for (uint16_t i = 0; i < a->nlabels; i++) {
            int pr = a->lbl[i].prio;
            if (pr != pass) continue;
            if (pr <= 1 && z < 12) continue;   /* sub 0/1 only at z >= 12 */
            if (pr == 2 && z < 5) continue;
            if (pr == 3 && z < 8) continue;
            if (pr == 4 && z < 10) continue;
            int font = (pr <= 1) ? 15 : (pr == 2) ? 13 : 12;
            uint16_t wlen = (uint16_t)utf8_to_utf16(&a->lpool[a->lbl[i].off],
                                                    a->lbl[i].len, a->wbuf, 60);
            if (!wlen) continue;
            int tw = (int)wlen * (font * 6 / 10);
            if (tw > 150) tw = 150;
            int tx = a->lbl[i].x - tw / 2;
            int ty = a->lbl[i].y - font - 3;
            if (tx < 2) tx = 2;
            if (tx + tw > LCD_W - 2) tx = LCD_W - 2 - tw;
            if (ty < MAP_Y0 + 1) ty = a->lbl[i].y + 3;
            if (ty + font > MAP_Y1 - 1) continue;
            if (!room_take(a, tx - 1, ty - 1, tw + 2, font + 2)) continue;
            draw_wstr(tx + 1, ty + 1, tw, font, a->wbuf, wlen, COL_LAND, (uint32_t)font, ALIGN_CENTER_VMID);
            draw_wstr(tx, ty, tw, font, a->wbuf, wlen, COL_TEXT, (uint32_t)font, ALIGN_CENTER_VMID);
            if (pr <= 1) fill_rect(a, a->lbl[i].x - 1, a->lbl[i].y - 1, 3, 3, COL_DOT);
        }
    }
}

/* ---------------------------------------------------------------- view */
static void set_scale(maps_t *a) {
    int z = a->zoom;
    /* 24-bit fixed point keeps ~0.1% accuracy even for the coarse levels */
    a->sh = 24;
    a->ky = (int32_t)(((int64_t)1 << a->sh) / UPP[z]);
    a->kx = (int32_t)(((int64_t)a->ky * 55876) >> 16);   /* cos(31.5 deg) */
}

static void clamp_view(maps_t *a) {
    if (a->cy < 29400000) a->cy = 29400000;
    if (a->cy > 33600000) a->cy = 33600000;
    if (a->cx < 34000000) a->cx = 34000000;
    if (a->cx > 36200000) a->cx = 36200000;
}

static void draw_hud(maps_t *a) {
    fill_bar(a, 0, HDR_Y, LCD_W, HDR_H, COL_HDR);
    fill_bar(a, 0, HDR_Y + HDR_H - 2, LCD_W, 2, COL_HDR2);
    static const uint16_t wt[] = { 0x05DE,0x05E4,0x05D5,0x05EA,' ',0x05D9,0x05E9,0x05E8,0x05D0,0x05DC };
    draw_wstr(48, HDR_Y, LCD_W - 56, HDR_H - 2, wt, 10, COL_WHITE, 16, ALIGN_CENTER_VMID);
    char zb[8];
    zb[0] = 'z'; zb[1] = (char)('0' + a->zoom / 10); zb[2] = (char)('0' + a->zoom % 10); zb[3] = 0;
    if (a->zoom < 10) { zb[1] = (char)('0' + a->zoom); zb[2] = 0; }
    draw_ascii(a, 4, HDR_Y, 40, HDR_H - 2, zb, COL_WHITE, 13, ALIGN_LEFT_VMID);
#ifdef DBG
    {
        char d[40]; int i = 0;
        d[i++] = 's'; d[i++] = (char)('0' + ZSEC[a->zoom]);
        d[i++] = ' ';
        int32_t v = a->si[ZSEC[a->zoom]].tile;
        char t[12]; int n = 0;
        if (!v) t[n++] = '0';
        while (v > 0) { t[n++] = (char)('0' + v % 10); v /= 10; }
        while (n) d[i++] = t[--n];
        d[i++] = ' ';
        v = a->kx; n = 0;
        if (!v) t[n++] = '0';
        while (v > 0) { t[n++] = (char)('0' + v % 10); v /= 10; }
        while (n) d[i++] = t[--n];
        d[i] = 0;
        draw_ascii(a, 40, HDR_Y, 180, HDR_H - 2, d, COL_WHITE, 11, ALIGN_LEFT_VMID);
    }
#endif

    fill_bar(a, 0, SK_Y, LCD_W, LCD_H - SK_Y, COL_HDR);
    static const uint16_t wl[] = { 0x05DE,0x05E4,0x05D5,0x05EA };                        /* מפות */
    static const uint16_t wr[] = { 0x05D9,0x05E6,0x05D9,0x05D0,0x05D4 };                   /* יציאה */
    if (a->nfiles >= 1) draw_wstr(4, SK_Y, 90, LCD_H - SK_Y, wl, 4, COL_WHITE, 12, ALIGN_LEFT_VMID);
    draw_wstr(LCD_W - 94, SK_Y, 90, LCD_H - SK_Y, wr, 5, COL_WHITE, 12, ALIGN_RIGHT_VMID);
    static const uint16_t wm[] = { '2','4','6','8',' ','/',' ','*','#' };
    draw_wstr(94, SK_Y, 52, LCD_H - SK_Y, wm, 9, COL_WHITE, 11, ALIGN_CENTER_VMID);
}

/* ---------------------------------------------------------------- chooser */
static void draw_bar_titles(maps_t *a, const uint16_t *l, uint16_t ll, const uint16_t *r, uint16_t rl) {
    fill_bar(a, 0, HDR_Y, LCD_W, HDR_H, COL_HDR);
    fill_bar(a, 0, HDR_Y + HDR_H - 2, LCD_W, 2, COL_HDR2);
    static const uint16_t wt[] = { 0x05D1,0x05D7,0x05D9,0x05E8,0x05EA,' ',0x05DE,0x05E4,0x05D4 }; /* בחירת מפה */
    draw_wstr(8, HDR_Y, LCD_W - 16, HDR_H - 2, wt, 9, COL_WHITE, 16, ALIGN_CENTER_VMID);
    fill_bar(a, 0, SK_Y, LCD_W, LCD_H - SK_Y, COL_HDR);
    if (l) draw_wstr(4, SK_Y, 100, LCD_H - SK_Y, l, ll, COL_WHITE, 12, ALIGN_LEFT_VMID);
    if (r) draw_wstr(LCD_W - 104, SK_Y, 100, LCD_H - SK_Y, r, rl, COL_WHITE, 12, ALIGN_RIGHT_VMID);
}

static const uint16_t W_SELECT[] = { 0x05D1,0x05D7,0x05E8 };                        /* בחר */
static const uint16_t W_EXIT[]   = { 0x05D9,0x05E6,0x05D9,0x05D0,0x05D4 };          /* יציאה */
static const uint16_t W_BACK[]   = { 0x05D7,0x05D6,0x05D5,0x05E8 };                 /* חזור */
static const uint16_t W_RETRY[]  = { 0x05E0,0x05E1,0x05D4,' ',0x05E9,0x05D5,0x05D1 }; /* נסה שוב */

static void render_chooser(maps_t *a) {
    fill_bar(a, 0, HDR_Y, LCD_W, LCD_H - HDR_Y, COL_LAND);
    if (a->mode == MODE_LIST) {
        draw_bar_titles(a, W_SELECT, 3, W_EXIT, 5);
        if (a->sel < a->top) a->top = a->sel;
        if (a->sel >= a->top + LIST_ROWS) a->top = (uint8_t)(a->sel - LIST_ROWS + 1);
        for (int r = 0; r < LIST_ROWS && a->top + r < a->nfiles; r++) {
            int i = a->top + r, y = MAP_Y0 + 2 + r * ROW_H;
            if (i == a->sel) fill_bar(a, 2, y, LCD_W - 4, ROW_H - 2, RGB(196,224,206));
            const uint16_t *p = a->path[i];
            int n = 0;
            while (p[n] && n < PATH_W) n++;
            if (n > 4) n -= 4;                       /* hide ".map" */
            draw_wstr(6, y, LCD_W - 12, ROW_H - 2, p, (uint16_t)n, COL_TEXT, 14, ALIGN_LEFT_VMID);
            if (i == (int)a->cur_file) fill_rect(a, LCD_W - 12, y + 10, 6, 6, COL_HDR);
        }
    } else {
        /* MODE_MSG */
        static const uint16_t m1[] = { 0x05DC,0x05D0,' ',0x05E0,0x05DE,0x05E6,0x05D0,' ',0x05DB,0x05E8,0x05D8,0x05D9,0x05E1,' ',
            0x05D6,0x05D9,0x05DB,0x05E8,0x05D5,0x05DF }; /* לא נמצא כרטיס זיכרון */
        static const uint16_t m2[] = { 0x05DC,0x05D0,' ',0x05E0,0x05DE,0x05E6,0x05D0,0x05D5,' ',0x05E7,0x05D1,0x05E6,0x05D9,' ',
            0x05DE,0x05E4,0x05D4,' ','(','*','.','m','a','p',')' }; /* לא נמצאו קבצי מפה (*.map) */
        static const uint16_t m3[] = { 0x05E7,0x05D5,0x05D1,0x05E5,' ',0x05D4,0x05DE,0x05E4,0x05D4,' ',0x05E4,0x05D2,0x05D5,0x05DD,' ',
            0x05D0,0x05D5,' ',0x05D0,0x05D9,0x05E0,0x05D5,' ',0x05E0,0x05D9,0x05EA,0x05DF,' ',0x05DC,0x05E7,0x05E8,0x05D9,0x05D0,0x05D4 };
            /* קובץ המפה פגום או אינו ניתן לקריאה */
        static const uint16_t hint[] = { 'E',':','\\',' ','/',' ','E',':','\\','m','a','p','s','\\' };
        const uint16_t *m = m1; uint16_t ml = sizeof(m1) / 2;
        if (a->msg == MSGT_NOFILES) { m = m2; ml = sizeof(m2) / 2; }
        else if (a->msg == MSGT_BADFILE) { m = m3; ml = sizeof(m3) / 2; }
        if (a->nfiles > 1) draw_bar_titles(a, W_BACK, 4, W_EXIT, 5);
        else draw_bar_titles(a, W_RETRY, 7, W_EXIT, 5);
        draw_wstr(10, 110, 220, 70, m, ml, RGB(180,30,30), 15, ALIGN_CENTER_VMID);
        if (a->msg != MSGT_BADFILE)
            draw_wstr(10, 190, 220, 30, hint, sizeof(hint) / 2, COL_TEXT, 13, ALIGN_CENTER_VMID);
    }
    GUI_RECT_T inv = { 0, HDR_Y, LCD_W - 1, LCD_H - 1 };
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, inv);
}

static void render(maps_t *a) {
    if (!a->win || !FN_MMK_IsFocusWin(a->win)) return;
    if (!get_fb(a)) return;

    if (a->mode != MODE_MAP || !a->loaded) {
        render_chooser(a);
        return;
    }

    set_scale(a);
    int sid = ZSEC[a->zoom];
    sechdr_t *h = &a->si[sid];
    if (!h->valid) {
        uint32_t base = sec_off(a, sid);
        if (base) {
            uint8_t b[17];
            if (pread(a, base, b, 17)) {
                h->oLat = (int32_t)be32(b); h->oLon = (int32_t)be32(b + 4);
                h->tile = (int32_t)be32(b + 8);
                h->cols = be16(b + 12); h->rows = be16(b + 14);
                h->quant = b[16]; h->valid = 1;
            }
        }
    }

    fill_rect(a, 0, MAP_Y0, LCD_W, MAP_Y1 - MAP_Y0, COL_LAND);
    a->nlabels = 0;
    a->lpool_len = 0;

    if (h->valid) {
        int32_t tile = h->tile;
        int32_t half_w = (int32_t)(((int64_t)(LCD_W / 2) << a->sh) / a->kx) + 1;
        int32_t half_h = (int32_t)(((int64_t)((MAP_Y1 - MAP_Y0) / 2) << a->sh) / a->ky) + 1;
        int c0 = (int)((a->cx - half_w - h->oLon) / tile) - 1;
        int c1 = (int)((a->cx + half_w - h->oLon) / tile) + 1;
        int r0 = (int)((a->cy - half_h - h->oLat) / tile) - 1;
        int r1 = (int)((a->cy + half_h - h->oLat) / tile) + 1;
        if (c0 < 0) c0 = 0;
        if (r0 < 0) r0 = 0;
        if (c1 >= (int)h->cols) c1 = (int)h->cols - 1;
        if (r1 >= (int)h->rows) r1 = (int)h->rows - 1;

        for (int r = r0; r <= r1; r++)
            for (int c = c0; c <= c1; c++)
                (void)decode_tile(a, sid, r, c, MODE_WATER);

        for (int r = r0; r <= r1; r++)
            for (int c = c0; c <= c1; c++)
                (void)decode_tile(a, sid, r, c, MODE_LAND);

        for (int r = r0; r <= r1; r++)
            for (int c = c0; c <= c1; c++)
                (void)decode_tile(a, sid, r, c, MODE_ROADS);

        draw_labels(a);
    }

    fill_rect(a, LCD_W / 2 - 6, MAP_CY, 13, 1, COL_DOT);
    fill_rect(a, LCD_W / 2, MAP_CY - 6, 1, 13, COL_DOT);
    draw_hud(a);

    GUI_RECT_T inv = { 0, HDR_Y, LCD_W - 1, LCD_H - 1 };
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, inv);
}

/* ---------------------------------------------------------------- window */
static uint32_t win_proc(uint32_t win, uint32_t msg, uint32_t param) {
    (void)param;
    maps_t *a = (maps_t *)FN_MMK_GetWinAddData(win);
    if (!a || a->magic != APP_MAGIC) return 0;

    if (msg == MSG_OPEN_WINDOW) {
        a->win = win;
        FN_GUIWIN_SetStbState(win);
        FN_GUIWIN_SetSoftkeyDisplay(win, 2, 1);
        FN_GUIWIN_SetTitleDisplay(win, 1);
        a->zoom = INIT_ZOOM;
        a->cx = 34781800; a->cy = 32085300;
        set_scale(a);
        start(a);
        FN_MMIDEFAULT_TurnOnBackLight();
        FN_MMIDEFAULT_AllowTurnOffBackLight(0);
        return 1;
    }
    if (msg == MSG_FULL_PAINT) { render(a); return 1; }
    if (msg == MSG_GET_FOCUS) {
        FN_MMIDEFAULT_TurnOnBackLight();
        FN_MMIDEFAULT_AllowTurnOffBackLight(0);
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
        return 1;
    }
    if (msg == MSG_LOSE_FOCUS) {
        FN_MMIDEFAULT_AllowTurnOffBackLight(1);
        return 1;
    }
    if (msg == MSG_CLOSE_WINDOW) {
        FN_MMIDEFAULT_AllowTurnOffBackLight(1);
        close_map(a);
        a->magic = 0;
        m_free(a);
        return 1;
    }
    if ((msg & 0xFB00u) == 0xFA00u) {
        uint8_t k = (uint8_t)(msg & 0xFFu);
        if (k == KEY_WEB) k = KEY_OK;
        if (k == KEY_RED) return 0;
        if (k == KEY_RSK) { FN_MMK_CloseWin(win); return 1; }
        if (a->mode == MODE_LIST) {
            if ((k == KEY_UP || k == KEY_2) && a->nfiles) a->sel = (uint8_t)(a->sel ? a->sel - 1 : a->nfiles - 1);
            else if ((k == KEY_DOWN || k == KEY_8) && a->nfiles) a->sel = (uint8_t)((a->sel + 1) % a->nfiles);
            else if (k == KEY_OK || k == KEY_LSK || k == KEY_5) open_map(a, a->sel);
            else return 0;
            FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
            return 1;
        }
        if (a->mode == MODE_MSG) {
            if (k == KEY_OK || k == KEY_LSK) {
                if (a->nfiles > 1 && a->msg == MSGT_BADFILE) a->mode = MODE_LIST;   /* back to the list */
                else start(a);                                                     /* rescan the card */
                FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
                return 1;
            }
            return 0;
        }
        if (k == KEY_LSK) {
            if (a->nfiles >= 1) {
                a->mode = MODE_LIST;
                if (a->cur_file < a->nfiles) a->sel = (uint8_t)a->cur_file;
                FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
                return 1;
            }
            return 0;
        }
        if (k == KEY_STAR && a->zoom > 0)  a->zoom--;
        else if (k == KEY_HASH && a->zoom < 12) a->zoom++;
        else if (k == KEY_5 || k == KEY_OK) { a->cx = 34781800; a->cy = 32085300; }
        else {
            int px = (LCD_W / 4);
            int py = ((MAP_Y1 - MAP_Y0) / 4);
            int32_t dx = (int32_t)(((int64_t)px << a->sh) / a->kx);
            int32_t dy = (int32_t)(((int64_t)py << a->sh) / a->ky);
            if (k == KEY_LEFT || k == KEY_4)  a->cx -= dx;
            else if (k == KEY_RIGHT || k == KEY_6) a->cx += dx;
            else if (k == KEY_UP || k == KEY_2)    a->cy += dy;
            else if (k == KEY_DOWN || k == KEY_8)  a->cy -= dy;
            else return 0;
        }
        clamp_view(a);
        set_scale(a);
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
        return 1;
    }
    return 0;
}

void Maps_Open(void) {
    maps_t *a = (maps_t *)m_alloc(sizeof(maps_t));
    if (!a) return;
    m_memset(a, 0, sizeof(*a));
    a->magic = APP_MAGIC;
    static const MMI_WIN_TAB_ITEM_T tab[3] = {
        { 0x0000F001u, (uint32_t)win_proc },
        { 0x0000F002u, WIN_ID_MAPS },
        { 0x0000F030u, 0 }
    };
    if (!FN_MMK_CreateWin(tab, a)) { a->magic = 0; m_free(a); }
}

void MapsLabel_Fill(MMI_STRING_T *out) {
    static const uint16_t w_name[] = { 0x05DE,0x05E4,0x05D5,0x05EA,' ',
        0x05D9,0x05E9,0x05E8,0x05D0,0x05DC, 0 }; /* מפות ישראל */
    if (out) { out->wstr_ptr = (uint16_t *)w_name; out->wstr_len = 10; out->is_ucs2 = 0; }
}
