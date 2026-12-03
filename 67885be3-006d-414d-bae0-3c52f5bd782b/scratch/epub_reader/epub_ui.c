#include "mocor_api.h"
#include "epub.h"
#include "util.h"

#define APP_WIN_ID          0x00330077u
#define LCD_W               240
#define LCD_H               320
#define STATUS_H            18
#define HDR_H               30
#define SOFTKEY_H           28

#define MAX_FILES           64
#define MAX_BOOKMARKS       8
#define CFG_MAGIC           0x45504231u /* "EPB1" */
#define POS_MAGIC           0x45505031u /* "EPP1" */

/* Color palette matching Holy Books (RGB565) */
#define C_CREAM_BG          0xEF9E
#define C_WHITE             0xFFFF
#define C_BLACK             0x0000
#define C_DARK_TEXT         0x18C3
#define C_DIVIDER           0xC71B
#define C_HDR_TOP           0x1E15
#define C_HDR_BOT           0x1552
#define C_SOFTKEY_BG        0xDEFB
#define C_MUTED             0x6B4D

#define C_NIGHT_BG          0x1082
#define C_NIGHT_TEXT        0xDEFB
#define C_NIGHT_HDR_TOP     0x2124
#define C_NIGHT_HDR_BOT     0x10A2
#define C_NIGHT_DIV         0x3186

#define C_SEPIA_BG          0xF718
#define C_SEPIA_TEXT        0x3122
#define C_SEPIA_HDR_TOP     0x7261
#define C_SEPIA_HDR_BOT     0x5180
#define C_SEPIA_DIV         0xCE34

#define C_ACCENT_BLUE       0x02B9
#define C_ACCENT_RED        0xB800
#define C_ACCENT_GREEN      0x0482
#define C_ACCENT_PURPLE     0x6013

typedef enum {
    STATE_EMPTY = 0,
    STATE_BROWSER,
    STATE_READER,
    STATE_MENU,
    STATE_TOC,
    STATE_BOOKMARKS,
    STATE_SETTINGS,
    STATE_ERROR
} app_state_t;

typedef enum {
    VIEW_NORMAL = 0,
    VIEW_NIGHT,
    VIEW_SEPIA,
    VIEW_FULLSCREEN,
    VIEW_COUNT
} view_mode_t;

typedef struct {
    uint32_t magic;
    uint8_t  font_idx;      /* 0=small(14), 1=med(17), 2=large(21) */
    uint8_t  spacing_idx;   /* 0=tight(2), 1=normal(5), 2=wide(9) */
    uint8_t  view_mode;     /* 0=normal, 1=night, 2=sepia, 3=fullscreen */
    uint8_t  title_color;   /* 0=blue, 1=red, 2=green, 3=purple, 4=default */
    uint8_t  show_nikud;    /* 1=show, 0=hide */
    uint8_t  keep_awake;    /* 0=off, 1=on */
    uint8_t  reserved[2];
    uint16_t last_book[260];
} epub_cfg_t;

typedef struct {
    uint16_t chapter;
    uint16_t pad;
    uint32_t byte_off;      /* proportional position inside chapter */
} epub_bm_t;

typedef struct {
    uint32_t  magic;
    uint16_t  cur_chapter;
    uint16_t  bm_count;
    uint32_t  cur_byte_off;
    epub_bm_t bms[MAX_BOOKMARKS];
} epub_pos_t;

typedef struct {
    uint16_t wname[64];
    uint8_t  is_dir;
} file_entry_t;

typedef struct {
    MMI_WIN_ID_T win_id;
    int          is_heb;
    app_state_t  state;
    app_state_t  prev_state;

    /* LCD layer cache */
    void        *fb;
    uint32_t     stride;
    uint32_t     lcd_w;
    uint32_t     lcd_h;
    uint32_t     is32bpp;

    /* Config & Position */
    epub_cfg_t   cfg;
    epub_pos_t   pos;
    epub_book_t  book;
    int          book_loaded;
    uint32_t     top_line;
    uint32_t     lines_per_page;

    /* Lists & Selection */
    int          sel_idx;
    int          scroll_idx;

    /* File Browser */
    uint16_t     cur_dir[260];
    file_entry_t files[MAX_FILES];
    int          file_count;

    /* Error code */
    int          err_code;
} app_ctx_t;

static uint32_t rgb565_to_8888(uint16_t c) {
    uint32_t r = ((c >> 11) & 0x1F);
    uint32_t g = ((c >> 5) & 0x3F);
    uint32_t b = (c & 0x1F);
    r = (r << 3) | (r >> 2);
    g = (g << 2) | (g >> 4);
    b = (b << 3) | (b >> 2);
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

static int lcd_acquire(app_ctx_t *ctx) {
    uint32_t s = 0, w = 0, h = 0;
    void *fb = NULL;
    if (!FN_GUILCD_GetLayerInfo(LCD_DEV_MAIN, &s, &w, &h, &fb) || !fb || w < LCD_W || h < LCD_H) return 0;
    uint32_t fmt = FN_GUILCD_GetPixelFormat(LCD_DEV_MAIN);
    ctx->fb = fb;
    ctx->stride = s;
    ctx->lcd_w = w;
    ctx->lcd_h = h;
    ctx->is32bpp = (fmt == 0 || fmt == 9) ? 1 : 0;
    return 1;
}

static void fill_rect(app_ctx_t *ctx, int x, int y, int w, int h, uint16_t color) {
    if (!ctx->fb) return;
    if (x < 0) { w += x; x = 0; }
    if (y < STATUS_H) { h -= (STATUS_H - y); y = STATUS_H; }
    if (x + w > (int)ctx->lcd_w) w = (int)ctx->lcd_w - x;
    if (y + h > (int)ctx->lcd_h) h = (int)ctx->lcd_h - y;
    if (w <= 0 || h <= 0) return;

    if (ctx->is32bpp) {
        uint32_t c32 = rgb565_to_8888(color);
        uint32_t *fb32 = (uint32_t *)ctx->fb;
        for (int yy = y; yy < y + h; yy++) {
            uint32_t *row = fb32 + yy * ctx->stride + x;
            for (int xx = 0; xx < w; xx++) row[xx] = c32;
        }
    } else {
        uint16_t *fb16 = (uint16_t *)ctx->fb;
        for (int yy = y; yy < y + h; yy++) {
            uint16_t *row = fb16 + yy * ctx->stride + x;
            for (int xx = 0; xx < w; xx++) row[xx] = color;
        }
    }
}

static uint16_t lerp_rgb565(uint16_t c1, uint16_t c2, int num, int den) {
    if (den <= 0) return c1;
    int r1 = (c1 >> 11) & 0x1F, g1 = (c1 >> 5) & 0x3F, b1 = c1 & 0x1F;
    int r2 = (c2 >> 11) & 0x1F, g2 = (c2 >> 5) & 0x3F, b2 = c2 & 0x1F;
    int r = r1 + ((r2 - r1) * num) / den;
    int g = g1 + ((g2 - g1) * num) / den;
    int b = b1 + ((b2 - b1) * num) / den;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void fill_grad_v(app_ctx_t *ctx, int x, int y, int w, int h, uint16_t top_c, uint16_t bot_c) {
    for (int i = 0; i < h; i++) {
        uint16_t c = lerp_rgb565(top_c, bot_c, i, (h > 1) ? (h - 1) : 1);
        fill_rect(ctx, x, y + i, w, 1, c);
    }
}

static void lcd_flush(void) {
    GUI_RECT_T r = { 0, STATUS_H, LCD_W - 1, LCD_H - 1 };
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, r);
}

static int wstr_has_hebrew(const uint16_t *w, uint16_t len) {
    for (uint16_t i = 0; i < len; i++) {
        if (w[i] >= 0x0590 && w[i] <= 0x05FF) return 1;
    }
    return 0;
}

static void draw_wstr_rect(int x, int y, int w, int h, const uint16_t *wstr, uint16_t len, uint16_t color, uint32_t font_sz, uint32_t align) {
    if (!wstr || len == 0 || w <= 0 || h <= 0) return;
    if (y < STATUS_H) { h -= (STATUS_H - y); y = STATUS_H; }
    if (h <= 0) return;

    GUI_RECT_T rect;
    rect.left   = (int16_t)x;
    rect.top    = (int16_t)y;
    rect.right  = (int16_t)(x + w - 1);
    rect.bottom = (int16_t)(y + h - 1);

    MMI_STRING_T ms;
    ms.wstr_ptr = (uint16_t *)wstr;
    ms.wstr_len = len;
    ms.is_ucs2  = 0;

    GUISTR_STYLE_T st;
    k_memset(&st, 0, sizeof(st));
    FN_GUISTR_STYLE_Init(&st, align, font_sz, color);
    FN_GUISTR_DrawTextInRect(LCD_DEV_MAIN, &rect, &rect, &ms, &st, GUISTR_STATE_STD, -1);
}

static void draw_utf8_rect(int x, int y, int w, int h, const char *utf8, uint16_t color, uint32_t font_sz, uint32_t align, int strip_nikud) {
    uint16_t wb[160];
    uint16_t wl = (uint16_t)k_utf8_to_wstr(wb, 160, utf8, k_strlen(utf8), strip_nikud);
    if (wl > 0) draw_wstr_rect(x, y, w, h, wb, wl, color, font_sz, align);
}

static uint32_t cfg_font_px(const epub_cfg_t *c) {
    if (c->font_idx == 0) return 14;
    if (c->font_idx == 2) return 21;
    return 17;
}

static uint32_t cfg_line_step(const epub_cfg_t *c) {
    uint32_t f = cfg_font_px(c);
    uint32_t sp = (c->spacing_idx == 0) ? 2 : (c->spacing_idx == 2 ? 9 : 5);
    return f + sp;
}

static uint16_t theme_bg(const epub_cfg_t *c) {
    if (c->view_mode == VIEW_NIGHT) return C_NIGHT_BG;
    if (c->view_mode == VIEW_SEPIA) return C_SEPIA_BG;
    return C_CREAM_BG;
}

static uint16_t theme_fg(const epub_cfg_t *c) {
    if (c->view_mode == VIEW_NIGHT) return C_NIGHT_TEXT;
    if (c->view_mode == VIEW_SEPIA) return C_SEPIA_TEXT;
    return C_DARK_TEXT;
}

static uint16_t theme_heading_fg(const epub_cfg_t *c) {
    if (c->view_mode == VIEW_NIGHT) {
        if (c->title_color == 1) return 0xFB2C;
        if (c->title_color == 2) return 0x67EC;
        if (c->title_color == 3) return 0xDCBF;
        if (c->title_color == 4) return C_WHITE;
        return 0x7E3F;
    }
    switch (c->title_color) {
        case 0: return C_ACCENT_BLUE;
        case 1: return C_ACCENT_RED;
        case 2: return C_ACCENT_GREEN;
        case 3: return C_ACCENT_PURPLE;
        default: return theme_fg(c);
    }
}

static void theme_hdr_colors(const epub_cfg_t *c, uint16_t *top_c, uint16_t *bot_c) {
    if (c->view_mode == VIEW_NIGHT) { *top_c = C_NIGHT_HDR_TOP; *bot_c = C_NIGHT_HDR_BOT; }
    else if (c->view_mode == VIEW_SEPIA) { *top_c = C_SEPIA_HDR_TOP; *bot_c = C_SEPIA_HDR_BOT; }
    else { *top_c = C_HDR_TOP; *bot_c = C_HDR_BOT; }
}

static void draw_header(app_ctx_t *ctx, const char *title_heb, const char *title_eng, const char *left_info) {
    uint16_t t = 0, b = 0;
    theme_hdr_colors(&ctx->cfg, &t, &b);
    fill_grad_v(ctx, 0, STATUS_H, LCD_W, HDR_H, t, b);

    const char *ttl = ctx->is_heb ? title_heb : title_eng;
    if (left_info && left_info[0]) {
        draw_utf8_rect(6, STATUS_H + 2, 76, HDR_H - 4, left_info, 0xCE79, 13, ALIGN_LEFT_VMID, 0);
        draw_utf8_rect(84, STATUS_H + 2, 150, HDR_H - 4, ttl, C_WHITE, 16, ctx->is_heb ? ALIGN_RIGHT_VMID : ALIGN_LEFT_VMID, 0);
    } else {
        draw_utf8_rect(8, STATUS_H + 2, LCD_W - 16, HDR_H - 4, ttl, C_WHITE, 17, ALIGN_CENTER_VMID, 0);
    }
}

static void draw_softkeys(app_ctx_t *ctx, const char *lsk_h, const char *lsk_e, const char *mid, const char *rsk_h, const char *rsk_e) {
    uint16_t bg = (ctx->cfg.view_mode == VIEW_NIGHT) ? C_NIGHT_HDR_BOT : C_SOFTKEY_BG;
    uint16_t fg = (ctx->cfg.view_mode == VIEW_NIGHT) ? C_NIGHT_TEXT : C_DARK_TEXT;
    uint16_t dv = (ctx->cfg.view_mode == VIEW_NIGHT) ? C_NIGHT_DIV : C_DIVIDER;

    int y = LCD_H - SOFTKEY_H;
    fill_rect(ctx, 0, y, LCD_W, 1, dv);
    fill_rect(ctx, 0, y + 1, LCD_W, SOFTKEY_H - 1, bg);

    const char *lsk = ctx->is_heb ? lsk_h : lsk_e;
    const char *rsk = ctx->is_heb ? rsk_h : rsk_e;
    if (lsk && lsk[0]) draw_utf8_rect(6, y + 2, 76, SOFTKEY_H - 4, lsk, fg, 15, ALIGN_LEFT_VMID, 0);
    if (mid && mid[0]) draw_utf8_rect(82, y + 2, 76, SOFTKEY_H - 4, mid, fg, 13, ALIGN_CENTER_VMID, 0);
    if (rsk && rsk[0]) draw_utf8_rect(158, y + 2, 76, SOFTKEY_H - 4, rsk, fg, 15, ALIGN_RIGHT_VMID, 0);
}

/* Config & Position Persistence */
static void get_cfg_path(uint16_t *out, char drive) {
    char p[32];
    p[0] = drive; p[1] = ':'; p[2] = '\\';
    k_strlcpy(p + 3, "epub_cfg.dat", sizeof(p) - 3);
    k_ascii_to_wstr(out, p, 32);
}

static void get_pos_path(uint16_t *out, const uint16_t *book_wpath) {
    char utf8[260];
    k_wstr_to_utf8(utf8, sizeof(utf8), book_wpath);
    uint32_t h = k_fnv1a(utf8);
    char p[48];
    char drive = (book_wpath[0] == 'D' || book_wpath[0] == 'd') ? 'D' : 'E';
    p[0] = drive; p[1] = ':'; p[2] = '\\';
    k_strlcpy(p + 3, "epub_p_", sizeof(p) - 3);
    k_u32_to_str(h, p + 10);
    size_t l = k_strlen(p);
    k_strlcpy(p + l, ".dat", sizeof(p) - l);
    k_ascii_to_wstr(out, p, 48);
}

static void load_cfg(app_ctx_t *ctx) {
    k_memset(&ctx->cfg, 0, sizeof(ctx->cfg));
    ctx->cfg.magic = CFG_MAGIC;
    ctx->cfg.font_idx = 1;      /* medium */
    ctx->cfg.spacing_idx = 1;   /* normal */
    ctx->cfg.view_mode = VIEW_NORMAL;
    ctx->cfg.title_color = 0;   /* blue */
    ctx->cfg.show_nikud = 1;    /* show */
    ctx->cfg.keep_awake = 0;    /* off */

    const char drives[2] = { 'E', 'D' };
    for (int i = 0; i < 2; i++) {
        uint16_t wp[32];
        get_cfg_path(wp, drives[i]);
        SFS_HANDLE h = FN_SFS_CreateFile(wp, SFS_MODE_READ_EXIST, 0, 0);
        if (h) {
            epub_cfg_t tmp;
            uint32_t rd = 0;
            if (FN_SFS_ReadFile(h, &tmp, sizeof(tmp), &rd, NULL) == 0 && rd == sizeof(tmp) && tmp.magic == CFG_MAGIC) {
                k_memcpy(&ctx->cfg, &tmp, sizeof(tmp));
                FN_SFS_CloseFile(h);
                return;
            }
            FN_SFS_CloseFile(h);
        }
    }
}

static void save_cfg(const app_ctx_t *ctx) {
    const char drives[2] = { 'E', 'D' };
    for (int i = 0; i < 2; i++) {
        uint16_t wp[32];
        get_cfg_path(wp, drives[i]);
        SFS_HANDLE h = FN_SFS_CreateFile(wp, SFS_MODE_WRITE_CREATE, 0, 0);
        if (h) {
            uint32_t wr = 0;
            FN_SFS_WriteFile(h, &ctx->cfg, sizeof(ctx->cfg), &wr, NULL);
            FN_SFS_CloseFile(h);
            if (wr == sizeof(ctx->cfg)) return;
        }
    }
}

static void load_book_pos(app_ctx_t *ctx, const uint16_t *book_wpath) {
    k_memset(&ctx->pos, 0, sizeof(ctx->pos));
    ctx->pos.magic = POS_MAGIC;
    uint16_t wp[48];
    get_pos_path(wp, book_wpath);
    SFS_HANDLE h = FN_SFS_CreateFile(wp, SFS_MODE_READ_EXIST, 0, 0);
    if (h) {
        epub_pos_t tmp;
        uint32_t rd = 0;
        if (FN_SFS_ReadFile(h, &tmp, sizeof(tmp), &rd, NULL) == 0 && rd == sizeof(tmp) && tmp.magic == POS_MAGIC) {
            k_memcpy(&ctx->pos, &tmp, sizeof(tmp));
        }
        FN_SFS_CloseFile(h);
    }
}

static void save_book_pos(app_ctx_t *ctx) {
    if (!ctx->book_loaded) return;
    ctx->pos.magic = POS_MAGIC;
    ctx->pos.cur_chapter = ctx->book.cur_chapter;
    if (ctx->book.line_count > 0 && ctx->top_line < ctx->book.line_count) {
        ctx->pos.cur_byte_off = ctx->book.lines[ctx->top_line].text_off;
    } else {
        ctx->pos.cur_byte_off = 0;
    }
    uint16_t wp[48];
    get_pos_path(wp, ctx->book.wpath);
    SFS_HANDLE h = FN_SFS_CreateFile(wp, SFS_MODE_WRITE_CREATE, 0, 0);
    if (h) {
        uint32_t wr = 0;
        FN_SFS_WriteFile(h, &ctx->pos, sizeof(ctx->pos), &wr, NULL);
        FN_SFS_CloseFile(h);
    }
}

static uint32_t find_line_for_byte_off(const epub_book_t *book, uint32_t byte_off) {
    if (!book || book->line_count == 0) return 0;
    for (uint32_t i = 0; i < book->line_count; i++) {
        if (book->lines[i].text_off >= byte_off) return i;
    }
    return book->line_count - 1;
}

static void update_lines_per_page(app_ctx_t *ctx) {
    int y0 = (ctx->cfg.view_mode == VIEW_FULLSCREEN) ? (STATUS_H + 4) : (STATUS_H + HDR_H + 4);
    int y1 = (ctx->cfg.view_mode == VIEW_FULLSCREEN) ? (LCD_H - 16) : (LCD_H - SOFTKEY_H - 4);
    uint32_t step = cfg_line_step(&ctx->cfg);
    uint32_t n = (uint32_t)(y1 - y0) / step;
    if (n < 3) n = 3;
    ctx->lines_per_page = n;
}

static void repaginate_preserve(app_ctx_t *ctx) {
    uint32_t saved_off = 0;
    if (ctx->book.line_count > 0 && ctx->top_line < ctx->book.line_count) {
        saved_off = ctx->book.lines[ctx->top_line].text_off;
    }
    epub_paginate(&ctx->book, cfg_font_px(&ctx->cfg), LCD_W - 16, ctx->cfg.show_nikud ? 0 : 1);
    update_lines_per_page(ctx);
    ctx->top_line = find_line_for_byte_off(&ctx->book, saved_off);
}

static int open_epub_and_resume(app_ctx_t *ctx, const uint16_t *wpath) {
    if (ctx->book_loaded) {
        save_book_pos(ctx);
        epub_close(&ctx->book);
        ctx->book_loaded = 0;
    }
    int rc = epub_open(&ctx->book, wpath);
    if (rc != 0) {
        ctx->err_code = rc;
        ctx->state = STATE_ERROR;
        return rc;
    }
    ctx->book_loaded = 1;
    k_wstrcpy(ctx->cfg.last_book, wpath, 260);
    save_cfg(ctx);

    load_book_pos(ctx, wpath);
    uint16_t ch = ctx->pos.cur_chapter;
    if (ch >= ctx->book.chapter_count) ch = 0;

    rc = epub_load_chapter(&ctx->book, ch);
    if (rc != 0) {
        ctx->err_code = rc;
        ctx->state = STATE_ERROR;
        return rc;
    }
    epub_paginate(&ctx->book, cfg_font_px(&ctx->cfg), LCD_W - 16, ctx->cfg.show_nikud ? 0 : 1);
    update_lines_per_page(ctx);
    ctx->top_line = find_line_for_byte_off(&ctx->book, ctx->pos.cur_byte_off);
    ctx->state = STATE_READER;
    return 0;
}

static void switch_chapter(app_ctx_t *ctx, uint16_t ch, uint32_t byte_off) {
    if (!ctx->book_loaded || ch >= ctx->book.chapter_count) return;
    int rc = epub_load_chapter(&ctx->book, ch);
    if (rc != 0) {
        ctx->err_code = rc;
        ctx->state = STATE_ERROR;
        return;
    }
    epub_paginate(&ctx->book, cfg_font_px(&ctx->cfg), LCD_W - 16, ctx->cfg.show_nikud ? 0 : 1);
    update_lines_per_page(ctx);
    ctx->top_line = find_line_for_byte_off(&ctx->book, byte_off);
    save_book_pos(ctx);
    ctx->state = STATE_READER;
}

/* File Browser Scanner */
static void scan_directory(app_ctx_t *ctx, const uint16_t *dir_wpath) {
    ctx->file_count = 0;
    ctx->sel_idx = 0;
    ctx->scroll_idx = 0;
    k_wstrcpy(ctx->cur_dir, dir_wpath, 260);

    size_t dl = k_wstrlen(ctx->cur_dir);
    if (dl > 0 && ctx->cur_dir[dl - 1] != '\\' && dl + 1 < 260) {
        ctx->cur_dir[dl++] = '\\';
        ctx->cur_dir[dl] = 0;
    }

    /* Add ".." entry if inside a subdirectory */
    if (dl > 3 && ctx->file_count < MAX_FILES) {
        file_entry_t *fe = &ctx->files[ctx->file_count++];
        k_ascii_to_wstr(fe->wname, "..", 64);
        fe->is_dir = 1;
    } else if (dl <= 3 && ctx->file_count < MAX_FILES) {
        /* Offer switching between E:\ (SD card) and D:\ (Phone) at root */
        file_entry_t *fe = &ctx->files[ctx->file_count++];
        char sw = (ctx->cur_dir[0] == 'E' || ctx->cur_dir[0] == 'e') ? 'D' : 'E';
        char buf[8] = { sw, ':', '\\', 0 };
        k_ascii_to_wstr(fe->wname, buf, 64);
        fe->is_dir = 1;
    }

    uint16_t pattern[264];
    k_wstrcpy(pattern, ctx->cur_dir, 260);
    size_t pl = k_wstrlen(pattern);
    pattern[pl++] = '*';
    pattern[pl] = 0;

    SFS_FIND_DATA_T *fd = (SFS_FIND_DATA_T *)os_alloc(sizeof(SFS_FIND_DATA_T));
    if (!fd) return;

    SFS_HANDLE fh = FN_SFS_FindFirstFile(pattern, fd);
    if (fh) {
        do {
            if (fd->name[0] == 0) continue;
            if (fd->name[0] == '.' && (fd->name[1] == 0 || (fd->name[1] == '.' && fd->name[2] == 0))) continue;
            int is_dir = (fd->attr & SFS_ATTR_DIR) ? 1 : 0;
            if (is_dir || k_wstr_ends_with_ci(fd->name, ".epub")) {
                if (ctx->file_count < MAX_FILES) {
                    file_entry_t *fe = &ctx->files[ctx->file_count++];
                    k_wstrcpy(fe->wname, fd->name, 64);
                    fe->is_dir = (uint8_t)is_dir;
                }
            }
        } while (FN_SFS_FindNextFile(fh, fd) == 0 && ctx->file_count < MAX_FILES);
        FN_SFS_FindClose(fh);
    }
    os_free(fd);
}

static int try_find_initial_epub(app_ctx_t *ctx) {
    static const char *dirs[] = { "E:\\EPUB\\", "E:\\Seforim\\", "E:\\", "D:\\EPUB\\", "D:\\" };
    SFS_FIND_DATA_T *fd = (SFS_FIND_DATA_T *)os_alloc(sizeof(SFS_FIND_DATA_T));
    if (!fd) return 0;

    for (int d = 0; d < 5; d++) {
        uint16_t pat[64];
        k_ascii_to_wstr(pat, dirs[d], 58);
        size_t l = k_wstrlen(pat);
        pat[l++] = '*'; pat[l++] = '.'; pat[l++] = 'e'; pat[l++] = 'p'; pat[l++] = 'u'; pat[l++] = 'b'; pat[l] = 0;
        SFS_HANDLE fh = FN_SFS_FindFirstFile(pat, fd);
        if (fh) {
            uint16_t full[260];
            k_ascii_to_wstr(full, dirs[d], 260);
            size_t dl = k_wstrlen(full);
            k_wstrcpy(full + dl, fd->name, 260 - dl);
            FN_SFS_FindClose(fh);
            os_free(fd);
            if (open_epub_and_resume(ctx, full) == 0) return 1;
            return 0;
        }
    }
    os_free(fd);
    return 0;
}

/* ==================== RENDERING ==================== */

static void paint_empty(app_ctx_t *ctx) {
    fill_rect(ctx, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, theme_bg(&ctx->cfg));
    draw_header(ctx, "קורא EPUB", "EPUB Reader", NULL);

    uint16_t fg = theme_fg(&ctx->cfg);
    draw_utf8_rect(8, 72, LCD_W - 16, 26, ctx->is_heb ? "לא נמצאו קבצי ספרים" : "No book files found", fg, 17, ALIGN_CENTER_VMID, 0);
    draw_utf8_rect(8, 104, LCD_W - 16, 26, ctx->is_heb ? "העתק קובץ epub לכרטיס" : "Copy an .epub file to", fg, 15, ALIGN_CENTER_VMID, 0);
    draw_utf8_rect(8, 130, LCD_W - 16, 26, ctx->is_heb ? "הזיכרון או בחר קובץ" : "the card or choose one", fg, 15, ALIGN_CENTER_VMID, 0);

    draw_softkeys(ctx, "בחירת קובץ", "Choose", NULL, "חזור", "Back");
}

static void paint_error(app_ctx_t *ctx) {
    fill_rect(ctx, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, theme_bg(&ctx->cfg));
    draw_header(ctx, "שגיאה", "Error", NULL);

    const char *msg_h = "קובץ לא תקין";
    const char *msg_e = "Bad file";
    if (ctx->err_code == -2) { msg_h = "אין מספיק זיכרון"; msg_e = "Not enough memory"; }
    else if (ctx->err_code == -3) { msg_h = "דחיסה לא נתמכת"; msg_e = "Compression unsupported"; }
    else if (ctx->err_code == -4) { msg_h = "הפרק גדול מדי"; msg_e = "Section too large"; }

    draw_utf8_rect(10, 110, LCD_W - 20, 32, ctx->is_heb ? msg_h : msg_e, theme_fg(&ctx->cfg), 18, ALIGN_CENTER_VMID, 0);
    draw_softkeys(ctx, "בחירת קובץ", "Choose", NULL, "חזור", "Back");
}

static void paint_list_rows(app_ctx_t *ctx, int count, int (*get_row)(app_ctx_t *ctx, int idx, char *buf, size_t cap, char *val_buf, size_t vcap)) {
    int y0 = STATUS_H + HDR_H;
    int row_h = 24;
    int vis = (LCD_H - SOFTKEY_H - y0) / row_h;
    if (ctx->sel_idx < ctx->scroll_idx) ctx->scroll_idx = ctx->sel_idx;
    if (ctx->sel_idx >= ctx->scroll_idx + vis) ctx->scroll_idx = ctx->sel_idx - vis + 1;
    if (ctx->scroll_idx < 0) ctx->scroll_idx = 0;

    uint16_t bg = (ctx->cfg.view_mode == VIEW_NIGHT) ? C_NIGHT_BG : C_WHITE;
    uint16_t fg = theme_fg(&ctx->cfg);
    uint16_t dv = (ctx->cfg.view_mode == VIEW_NIGHT) ? C_NIGHT_DIV : C_DIVIDER;

    fill_rect(ctx, 0, y0, LCD_W, LCD_H - SOFTKEY_H - y0, bg);

    for (int r = 0; r < vis && (ctx->scroll_idx + r) < count; r++) {
        int idx = ctx->scroll_idx + r;
        int ry = y0 + r * row_h;
        int is_sel = (idx == ctx->sel_idx);

        if (is_sel) {
            fill_grad_v(ctx, 0, ry, LCD_W, row_h, C_HDR_TOP, C_HDR_BOT);
        } else {
            fill_rect(ctx, 0, ry + row_h - 1, LCD_W, 1, dv);
        }

        char label[96], val[48];
        label[0] = val[0] = 0;
        get_row(ctx, idx, label, sizeof(label), val, sizeof(val));

        uint16_t tc = is_sel ? C_WHITE : fg;
        if (val[0]) {
            draw_utf8_rect(8, ry + 1, 86, row_h - 3, val, is_sel ? 0xFFE0 : C_ACCENT_BLUE, 14, ALIGN_LEFT_VMID, 0);
            draw_utf8_rect(96, ry + 1, 136, row_h - 3, label, tc, 15, ctx->is_heb ? ALIGN_RIGHT_VMID : ALIGN_LEFT_VMID, 0);
        } else {
            draw_utf8_rect(8, ry + 1, LCD_W - 16, row_h - 3, label, tc, 15, ctx->is_heb ? ALIGN_RIGHT_VMID : ALIGN_LEFT_VMID, 0);
        }
    }
}

static int row_browser(app_ctx_t *ctx, int idx, char *buf, size_t cap, char *val, size_t vcap) {
    (void)vcap; val[0] = 0;
    const file_entry_t *fe = &ctx->files[idx];
    char tmp[80];
    k_wstr_to_utf8(tmp, sizeof(tmp), fe->wname);
    if (fe->is_dir) {
        buf[0] = '[';
        k_strlcpy(buf + 1, tmp, cap - 3);
        size_t l = k_strlen(buf);
        buf[l++] = ']'; buf[l] = 0;
    } else {
        k_strlcpy(buf, tmp, cap);
    }
    return 0;
}

static void paint_browser(app_ctx_t *ctx) {
    char dir_utf8[96];
    k_wstr_to_utf8(dir_utf8, sizeof(dir_utf8), ctx->cur_dir);
    draw_header(ctx, "בחירת קובץ", "Choose file", dir_utf8);

    if (ctx->file_count == 0) {
        fill_rect(ctx, 0, STATUS_H + HDR_H, LCD_W, LCD_H - STATUS_H - HDR_H - SOFTKEY_H, theme_bg(&ctx->cfg));
        draw_utf8_rect(10, 120, LCD_W - 20, 30, ctx->is_heb ? "אין תיקיות או קבצי epub" : "No folders or .epub files", theme_fg(&ctx->cfg), 15, ALIGN_CENTER_VMID, 0);
    } else {
        paint_list_rows(ctx, ctx->file_count, row_browser);
    }
    draw_softkeys(ctx, "פתח", "Open", NULL, "חזור", "Back");
}

static int row_menu(app_ctx_t *ctx, int idx, char *buf, size_t cap, char *val, size_t vcap) {
    (void)vcap; val[0] = 0;
    static const char *heb_items[9] = {
        "תוכן עניינים", "הפרק הבא", "הפרק הקודם", "סימניות",
        "הוסף סימניה", "להתחלה (1)", "לסוף הפרק (3)", "הגדרות", "בחירת קובץ"
    };
    static const char *eng_items[9] = {
        "Table of contents", "Next section", "Previous section", "Bookmarks",
        "Add bookmark", "Go to start (1)", "Go to end (3)", "Settings", "Choose file"
    };
    k_strlcpy(buf, ctx->is_heb ? heb_items[idx] : eng_items[idx], cap);
    return 0;
}

static void paint_menu(app_ctx_t *ctx) {
    draw_header(ctx, "תפריט", "Menu", NULL);
    paint_list_rows(ctx, 9, row_menu);
    draw_softkeys(ctx, "אישור", "OK", NULL, "חזרה", "Back");
}

static int row_toc(app_ctx_t *ctx, int idx, char *buf, size_t cap, char *val, size_t vcap) {
    char num[12];
    k_u32_to_str((uint32_t)(idx + 1), num);
    if (ctx->book.chapters[idx].title[0]) {
        k_strlcpy(buf, ctx->book.chapters[idx].title, cap);
        k_strlcpy(val, num, vcap);
    } else {
        k_strlcpy(buf, ctx->is_heb ? "פרק " : "Section ", cap);
        size_t l = k_strlen(buf);
        k_strlcpy(buf + l, num, cap - l);
        val[0] = 0;
    }
    return 0;
}

static void paint_toc(app_ctx_t *ctx) {
    draw_header(ctx, "תוכן עניינים", "Chapters", NULL);
    paint_list_rows(ctx, ctx->book.chapter_count, row_toc);
    draw_softkeys(ctx, "פתח", "Open", NULL, "חזרה", "Back");
}

static int row_bookmarks(app_ctx_t *ctx, int idx, char *buf, size_t cap, char *val, size_t vcap) {
    (void)vcap; val[0] = 0;
    const epub_bm_t *bm = &ctx->pos.bms[idx];
    char n1[12], n2[12];
    k_u32_to_str((uint32_t)(bm->chapter + 1), n1);
    uint32_t pct = (bm->byte_off / 100) + 1;
    k_u32_to_str(pct, n2);
    k_strlcpy(buf, ctx->is_heb ? "פרק " : "Ch ", cap);
    size_t l = k_strlen(buf);
    k_strlcpy(buf + l, n1, cap - l);
    l = k_strlen(buf);
    k_strlcpy(buf + l, ctx->is_heb ? " · מיקום " : " · pos ", cap - l);
    l = k_strlen(buf);
    k_strlcpy(buf + l, n2, cap - l);
    return 0;
}

static void paint_bookmarks(app_ctx_t *ctx) {
    draw_header(ctx, "סימניות", "Bookmarks", NULL);
    if (ctx->pos.bm_count == 0) {
        fill_rect(ctx, 0, STATUS_H + HDR_H, LCD_W, LCD_H - STATUS_H - HDR_H - SOFTKEY_H, theme_bg(&ctx->cfg));
        draw_utf8_rect(10, 120, LCD_W - 20, 30, ctx->is_heb ? "אין סימניות שמורות" : "No saved bookmarks", theme_fg(&ctx->cfg), 15, ALIGN_CENTER_VMID, 0);
        draw_softkeys(ctx, NULL, NULL, NULL, "חזרה", "Back");
    } else {
        paint_list_rows(ctx, ctx->pos.bm_count, row_bookmarks);
        draw_softkeys(ctx, "עבור", "Go", "* מחק", "חזרה", "Back");
    }
}

static int row_settings(app_ctx_t *ctx, int idx, char *buf, size_t cap, char *val, size_t vcap) {
    static const char *heb_lbl[6] = { "גודל כתב", "מרווח שורות", "מצב תצוגה", "צבע כותרות", "הצגת ניקוד", "מסך תמיד דלוק" };
    static const char *eng_lbl[6] = { "Font size", "Line spacing", "Display mode", "Title color", "Show niqqud", "Keep screen on" };
    k_strlcpy(buf, ctx->is_heb ? heb_lbl[idx] : eng_lbl[idx], cap);

    if (idx == 0) {
        static const char *hv[3] = { "קטן", "בינוני", "גדול" };
        static const char *ev[3] = { "Small", "Medium", "Large" };
        k_strlcpy(val, ctx->is_heb ? hv[ctx->cfg.font_idx % 3] : ev[ctx->cfg.font_idx % 3], vcap);
    } else if (idx == 1) {
        static const char *hv[3] = { "צפוף", "רגיל", "מרווח" };
        static const char *ev[3] = { "Tight", "Normal", "Wide" };
        k_strlcpy(val, ctx->is_heb ? hv[ctx->cfg.spacing_idx % 3] : ev[ctx->cfg.spacing_idx % 3], vcap);
    } else if (idx == 2) {
        static const char *hv[4] = { "רגיל", "מצב לילה", "ספיה", "מסך מלא" };
        static const char *ev[4] = { "Normal", "Night", "Sepia", "Fullscreen" };
        k_strlcpy(val, ctx->is_heb ? hv[ctx->cfg.view_mode % 4] : ev[ctx->cfg.view_mode % 4], vcap);
    } else if (idx == 3) {
        static const char *hv[5] = { "כחול", "אדום", "ירוק", "סגול", "רגיל" };
        static const char *ev[5] = { "Blue", "Red", "Green", "Purple", "Default" };
        k_strlcpy(val, ctx->is_heb ? hv[ctx->cfg.title_color % 5] : ev[ctx->cfg.title_color % 5], vcap);
    } else if (idx == 4) {
        k_strlcpy(val, ctx->cfg.show_nikud ? (ctx->is_heb ? "הצג" : "Show") : (ctx->is_heb ? "אל תציג" : "Hide"), vcap);
    } else {
        k_strlcpy(val, ctx->cfg.keep_awake ? (ctx->is_heb ? "דלוק" : "On") : (ctx->is_heb ? "כבוי" : "Off"), vcap);
    }
    return 0;
}

static void paint_settings(app_ctx_t *ctx) {
    draw_header(ctx, "הגדרות", "Settings", NULL);
    paint_list_rows(ctx, 6, row_settings);
    draw_softkeys(ctx, "שנה", "Change", NULL, "חזרה", "Back");
}

static void paint_reader(app_ctx_t *ctx) {
    uint16_t bg = theme_bg(&ctx->cfg);
    uint16_t fg = theme_fg(&ctx->cfg);
    uint16_t hfg = theme_heading_fg(&ctx->cfg);
    int fs = (int)cfg_font_px(&ctx->cfg);
    int step = (int)cfg_line_step(&ctx->cfg);
    int strip_nk = ctx->cfg.show_nikud ? 0 : 1;

    fill_rect(ctx, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, bg);

    /* Build chapter/progress info string "X/Y ZZ%" */
    char info[32];
    char b1[12], b2[12], b3[12];
    k_u32_to_str((uint32_t)(ctx->book.cur_chapter + 1), b1);
    k_u32_to_str((uint32_t)ctx->book.chapter_count, b2);
    uint32_t pct = (ctx->book.line_count > 1) ? ((ctx->top_line * 100) / (ctx->book.line_count - 1)) : 100;
    if (pct > 100) pct = 100;
    k_u32_to_str(pct, b3);
    k_strlcpy(info, b1, sizeof(info));
    size_t il = k_strlen(info);
    info[il++] = '/';
    k_strlcpy(info + il, b2, sizeof(info) - il);
    il = k_strlen(info);
    info[il++] = ' ';
    k_strlcpy(info + il, b3, sizeof(info) - il);
    il = k_strlen(info);
    info[il++] = '%'; info[il] = 0;

    int y0 = STATUS_H + 4;
    if (ctx->cfg.view_mode != VIEW_FULLSCREEN) {
        const char *ttl = ctx->book.chapters[ctx->book.cur_chapter].title[0]
            ? ctx->book.chapters[ctx->book.cur_chapter].title
            : ctx->book.book_title;
        draw_header(ctx, ttl, ttl, info);
        y0 = STATUS_H + HDR_H + 4;
    }

    int y_end = (ctx->cfg.view_mode == VIEW_FULLSCREEN) ? (LCD_H - 16) : (LCD_H - SOFTKEY_H - 4);
    uint16_t wb[256];
    uint32_t max_l = ctx->book.line_count;

    for (uint32_t row = 0; row < ctx->lines_per_page && (ctx->top_line + row) < max_l; row++) {
        int ry = y0 + (int)row * step;
        if (ry + fs > y_end) break;
        const epub_line_t *ln = &ctx->book.lines[ctx->top_line + row];
        if (ln->byte_len == 0) continue;
        uint16_t wl = (uint16_t)k_utf8_to_wstr(wb, 256, ctx->book.clean_utf8 + ln->text_off, ln->byte_len, strip_nk);
        if (wl == 0) continue;
        uint32_t align = wstr_has_hebrew(wb, wl) ? ALIGN_RIGHT_VMID : ALIGN_LEFT_VMID;
        uint16_t col = ln->is_heading ? hfg : fg;
        uint32_t lfs = ln->is_heading ? (uint32_t)(fs + 2) : (uint32_t)fs;
        draw_wstr_rect(8, ry, LCD_W - 16, step, wb, wl, col, lfs, align);
    }

    /* Thin vertical scrollbar on left side */
    if (max_l > ctx->lines_per_page) {
        int track_h = y_end - y0;
        int thumb_h = (int)((track_h * ctx->lines_per_page) / max_l);
        if (thumb_h < 10) thumb_h = 10;
        int thumb_y = y0 + (int)(((track_h - thumb_h) * ctx->top_line) / (max_l - ctx->lines_per_page));
        fill_rect(ctx, 2, y0, 2, track_h, C_DIVIDER);
        fill_rect(ctx, 2, thumb_y, 2, thumb_h, C_ACCENT_BLUE);
    }

    if (ctx->cfg.view_mode == VIEW_FULLSCREEN) {
        draw_utf8_rect(8, LCD_H - 15, LCD_W - 16, 14, info, C_MUTED, 12, ALIGN_CENTER_VMID, 0);
    } else {
        draw_softkeys(ctx, "תפריט", "Menu", "# תצוגה", "חזור", "Back");
    }
}

static void paint_all(app_ctx_t *ctx) {
    if (!lcd_acquire(ctx)) return;
    switch (ctx->state) {
        case STATE_EMPTY:     paint_empty(ctx); break;
        case STATE_BROWSER:   paint_browser(ctx); break;
        case STATE_READER:    paint_reader(ctx); break;
        case STATE_MENU:      paint_menu(ctx); break;
        case STATE_TOC:       paint_toc(ctx); break;
        case STATE_BOOKMARKS: paint_bookmarks(ctx); break;
        case STATE_SETTINGS:  paint_settings(ctx); break;
        case STATE_ERROR:     paint_error(ctx); break;
    }
    lcd_flush();
}

/* ==================== INPUT HANDLING ==================== */

static void apply_backlight_cfg(const app_ctx_t *ctx) {
    FN_MMIDEFAULT_TurnOnBackLight();
    FN_MMIDEFAULT_AllowTurnOffBackLight(ctx->cfg.keep_awake ? 0 : 1);
}

static void handle_key(app_ctx_t *ctx, uint8_t key, int is_long) {
    if (ctx->state == STATE_EMPTY || ctx->state == STATE_ERROR) {
        if (is_long) return;
        if (key == KEY_LSK || key == KEY_OK || key == KEY_5) {
            uint16_t root[8];
            k_ascii_to_wstr(root, "E:\\", 8);
            scan_directory(ctx, root);
            if (ctx->file_count <= 1) {
                k_ascii_to_wstr(root, "D:\\", 8);
                scan_directory(ctx, root);
            }
            ctx->state = STATE_BROWSER;
        } else if (key == KEY_RSK) {
            FN_MMK_CloseWin(ctx->win_id);
            return;
        }
        paint_all(ctx);
        return;
    }

    if (ctx->state == STATE_BROWSER) {
        if (key == KEY_UP || key == KEY_2) {
            if (ctx->file_count > 0) ctx->sel_idx = (ctx->sel_idx > 0) ? (ctx->sel_idx - 1) : (ctx->file_count - 1);
        } else if (key == KEY_DOWN || key == KEY_8) {
            if (ctx->file_count > 0) ctx->sel_idx = (ctx->sel_idx + 1) % ctx->file_count;
        } else if (!is_long && (key == KEY_LSK || key == KEY_OK || key == KEY_5)) {
            if (ctx->file_count > 0) {
                const file_entry_t *fe = &ctx->files[ctx->sel_idx];
                if (fe->is_dir) {
                    if (fe->wname[0] == '.' && fe->wname[1] == '.' && fe->wname[2] == 0) {
                        size_t l = k_wstrlen(ctx->cur_dir);
                        if (l > 3) {
                            l--;
                            while (l > 3 && ctx->cur_dir[l - 1] != '\\') l--;
                            ctx->cur_dir[l] = 0;
                        }
                        scan_directory(ctx, ctx->cur_dir);
                    } else if (fe->wname[1] == ':' && fe->wname[2] == '\\') {
                        scan_directory(ctx, fe->wname);
                    } else {
                        uint16_t ndir[260];
                        k_wstrcpy(ndir, ctx->cur_dir, 260);
                        size_t dl = k_wstrlen(ndir);
                        k_wstrcpy(ndir + dl, fe->wname, 260 - dl);
                        scan_directory(ctx, ndir);
                    }
                } else {
                    uint16_t full[260];
                    k_wstrcpy(full, ctx->cur_dir, 260);
                    size_t dl = k_wstrlen(full);
                    k_wstrcpy(full + dl, fe->wname, 260 - dl);
                    open_epub_and_resume(ctx, full);
                }
            }
        } else if (!is_long && key == KEY_RSK) {
            if (ctx->book_loaded) ctx->state = STATE_READER;
            else { FN_MMK_CloseWin(ctx->win_id); return; }
        }
        paint_all(ctx);
        return;
    }

    if (ctx->state == STATE_MENU) {
        if (key == KEY_UP || key == KEY_2) {
            ctx->sel_idx = (ctx->sel_idx > 0) ? (ctx->sel_idx - 1) : 8;
        } else if (key == KEY_DOWN || key == KEY_8) {
            ctx->sel_idx = (ctx->sel_idx + 1) % 9;
        } else if (!is_long && (key == KEY_LSK || key == KEY_OK || key == KEY_5)) {
            switch (ctx->sel_idx) {
                case 0: ctx->sel_idx = ctx->book.cur_chapter; ctx->scroll_idx = 0; ctx->state = STATE_TOC; break;
                case 1: switch_chapter(ctx, (uint16_t)(ctx->book.cur_chapter + 1), 0); break;
                case 2: if (ctx->book.cur_chapter > 0) switch_chapter(ctx, (uint16_t)(ctx->book.cur_chapter - 1), 0); else ctx->state = STATE_READER; break;
                case 3: ctx->sel_idx = 0; ctx->scroll_idx = 0; ctx->state = STATE_BOOKMARKS; break;
                case 4:
                    if (ctx->pos.bm_count < MAX_BOOKMARKS && ctx->book.line_count > 0) {
                        epub_bm_t *bm = &ctx->pos.bms[ctx->pos.bm_count++];
                        bm->chapter = ctx->book.cur_chapter;
                        bm->byte_off = ctx->book.lines[ctx->top_line].text_off;
                        save_book_pos(ctx);
                    }
                    ctx->state = STATE_READER;
                    break;
                case 5: ctx->top_line = 0; save_book_pos(ctx); ctx->state = STATE_READER; break;
                case 6: ctx->top_line = (ctx->book.line_count > ctx->lines_per_page) ? (ctx->book.line_count - ctx->lines_per_page) : 0; save_book_pos(ctx); ctx->state = STATE_READER; break;
                case 7: ctx->sel_idx = 0; ctx->scroll_idx = 0; ctx->state = STATE_SETTINGS; break;
                case 8: {
                    uint16_t root[8];
                    k_ascii_to_wstr(root, "E:\\", 8);
                    scan_directory(ctx, root);
                    ctx->state = STATE_BROWSER;
                    break;
                }
            }
        } else if (!is_long && key == KEY_RSK) {
            ctx->state = STATE_READER;
        }
        paint_all(ctx);
        return;
    }

    if (ctx->state == STATE_TOC) {
        int n = ctx->book.chapter_count;
        if (key == KEY_UP || key == KEY_2) {
            if (n > 0) ctx->sel_idx = (ctx->sel_idx > 0) ? (ctx->sel_idx - 1) : (n - 1);
        } else if (key == KEY_DOWN || key == KEY_8) {
            if (n > 0) ctx->sel_idx = (ctx->sel_idx + 1) % n;
        } else if (!is_long && (key == KEY_LSK || key == KEY_OK || key == KEY_5)) {
            switch_chapter(ctx, (uint16_t)ctx->sel_idx, 0);
        } else if (!is_long && key == KEY_RSK) {
            ctx->state = STATE_MENU; ctx->sel_idx = 0;
        }
        paint_all(ctx);
        return;
    }

    if (ctx->state == STATE_BOOKMARKS) {
        int n = ctx->pos.bm_count;
        if (key == KEY_UP || key == KEY_2) {
            if (n > 0) ctx->sel_idx = (ctx->sel_idx > 0) ? (ctx->sel_idx - 1) : (n - 1);
        } else if (key == KEY_DOWN || key == KEY_8) {
            if (n > 0) ctx->sel_idx = (ctx->sel_idx + 1) % n;
        } else if (!is_long && (key == KEY_LSK || key == KEY_OK || key == KEY_5)) {
            if (n > 0) {
                epub_bm_t bm = ctx->pos.bms[ctx->sel_idx];
                switch_chapter(ctx, bm.chapter, bm.byte_off);
            }
        } else if (!is_long && key == KEY_STAR && n > 0) {
            for (int i = ctx->sel_idx; i + 1 < n; i++) ctx->pos.bms[i] = ctx->pos.bms[i + 1];
            ctx->pos.bm_count--;
            if (ctx->sel_idx >= ctx->pos.bm_count && ctx->sel_idx > 0) ctx->sel_idx--;
            save_book_pos(ctx);
        } else if (!is_long && key == KEY_RSK) {
            ctx->state = STATE_MENU; ctx->sel_idx = 3;
        }
        paint_all(ctx);
        return;
    }

    if (ctx->state == STATE_SETTINGS) {
        if (key == KEY_UP || key == KEY_2) {
            ctx->sel_idx = (ctx->sel_idx > 0) ? (ctx->sel_idx - 1) : 5;
        } else if (key == KEY_DOWN || key == KEY_8) {
            ctx->sel_idx = (ctx->sel_idx + 1) % 6;
        } else if (!is_long && (key == KEY_LSK || key == KEY_OK || key == KEY_5 || key == KEY_RIGHT || key == KEY_LEFT)) {
            int delta = (key == KEY_LEFT) ? -1 : 1;
            int need_repag = 0;
            switch (ctx->sel_idx) {
                case 0: ctx->cfg.font_idx    = (uint8_t)((ctx->cfg.font_idx + 3 + delta) % 3); need_repag = 1; break;
                case 1: ctx->cfg.spacing_idx = (uint8_t)((ctx->cfg.spacing_idx + 3 + delta) % 3); need_repag = 1; break;
                case 2: ctx->cfg.view_mode   = (uint8_t)((ctx->cfg.view_mode + 4 + delta) % 4); need_repag = 1; break;
                case 3: ctx->cfg.title_color = (uint8_t)((ctx->cfg.title_color + 5 + delta) % 5); break;
                case 4: ctx->cfg.show_nikud  = (uint8_t)(ctx->cfg.show_nikud ^ 1); need_repag = 1; break;
                case 5: ctx->cfg.keep_awake  = (uint8_t)(ctx->cfg.keep_awake ^ 1); apply_backlight_cfg(ctx); break;
            }
            save_cfg(ctx);
            if (need_repag && ctx->book_loaded) repaginate_preserve(ctx);
        } else if (!is_long && key == KEY_RSK) {
            ctx->state = STATE_READER;
        }
        paint_all(ctx);
        return;
    }

    /* STATE_READER */
    uint32_t max_top = (ctx->book.line_count > ctx->lines_per_page) ? (ctx->book.line_count - ctx->lines_per_page) : 0;
    if (key == KEY_UP || key == KEY_2) {
        if (ctx->top_line > 0) ctx->top_line--;
    } else if (key == KEY_DOWN || key == KEY_8) {
        if (ctx->top_line < max_top) ctx->top_line++;
    } else if (key == KEY_LEFT) {
        /* Page up in Hebrew / prev page */
        if (ctx->top_line >= ctx->lines_per_page) ctx->top_line -= ctx->lines_per_page;
        else if (ctx->top_line > 0) ctx->top_line = 0;
        else if (!is_long && ctx->book.cur_chapter > 0) { switch_chapter(ctx, (uint16_t)(ctx->book.cur_chapter - 1), 0); return; }
    } else if (key == KEY_RIGHT) {
        /* Page down */
        if (ctx->top_line + ctx->lines_per_page <= max_top) ctx->top_line += ctx->lines_per_page;
        else if (ctx->top_line < max_top) ctx->top_line = max_top;
        else if (!is_long && ctx->book.cur_chapter + 1 < ctx->book.chapter_count) { switch_chapter(ctx, (uint16_t)(ctx->book.cur_chapter + 1), 0); return; }
    } else if (!is_long && key == KEY_4) {
        if (ctx->book.cur_chapter > 0) { switch_chapter(ctx, (uint16_t)(ctx->book.cur_chapter - 1), 0); return; }
    } else if (!is_long && key == KEY_6) {
        if (ctx->book.cur_chapter + 1 < ctx->book.chapter_count) { switch_chapter(ctx, (uint16_t)(ctx->book.cur_chapter + 1), 0); return; }
    } else if (!is_long && key == KEY_1) {
        ctx->top_line = 0;
    } else if (!is_long && key == KEY_3) {
        ctx->top_line = max_top;
    } else if (!is_long && key == KEY_HASH) {
        ctx->cfg.view_mode = (uint8_t)((ctx->cfg.view_mode + 1) % VIEW_COUNT);
        save_cfg(ctx);
        update_lines_per_page(ctx);
    } else if (!is_long && key == KEY_STAR) {
        ctx->cfg.font_idx = (uint8_t)((ctx->cfg.font_idx + 1) % 3);
        save_cfg(ctx);
        repaginate_preserve(ctx);
    } else if (!is_long && key == KEY_0) {
        if (ctx->pos.bm_count < MAX_BOOKMARKS && ctx->book.line_count > 0) {
            epub_bm_t *bm = &ctx->pos.bms[ctx->pos.bm_count++];
            bm->chapter = ctx->book.cur_chapter;
            bm->byte_off = ctx->book.lines[ctx->top_line].text_off;
            save_book_pos(ctx);
        }
    } else if (!is_long && (key == KEY_LSK || key == KEY_OK || key == KEY_5)) {
        ctx->sel_idx = 0;
        ctx->scroll_idx = 0;
        ctx->state = STATE_MENU;
    } else if (!is_long && key == KEY_RSK) {
        save_book_pos(ctx);
        FN_MMK_CloseWin(ctx->win_id);
        return;
    }
    paint_all(ctx);
}

static uint32_t EpubWinProc(MMI_WIN_ID_T win_id, MMI_MESSAGE_ID_E msg_id, void *param) {
    (void)param;
    uint8_t key = (uint8_t)(msg_id & 0xFF);
    uint32_t hi = (msg_id & 0xFF00);

    /* Never swallow KEY_RED (hangup/home) */
    if (key == KEY_RED && ((msg_id & 0xFB00) == 0xFA00)) {
        return 0;
    }

    app_ctx_t *ctx = (app_ctx_t *)FN_MMK_GetWinAddData(win_id);
    if (!ctx) return 0;

    if (msg_id == MSG_OPEN_WINDOW) {
        ctx->win_id = win_id;
        FN_GUIWIN_SetStbState(win_id);
        FN_GUIWIN_SetSoftkeyDisplay(win_id, 2, 1);
        FN_GUIWIN_SetTitleDisplay(win_id, 1);

        /* Detect phone language (Hebrew if U+0590..U+05FF) */
        MMI_STRING_T ls;
        k_memset(&ls, 0, sizeof(ls));
        FN_MMI_GetLabelTextByLang(0x40000019u, &ls);
        ctx->is_heb = (ls.wstr_ptr && ls.wstr_len > 0 && ls.wstr_ptr[0] >= 0x0590 && ls.wstr_ptr[0] <= 0x05FF) ? 1 : 0;

        load_cfg(ctx);
        apply_backlight_cfg(ctx);

        if (ctx->cfg.last_book[0] && open_epub_and_resume(ctx, ctx->cfg.last_book) == 0) {
            return 1;
        }
        if (try_find_initial_epub(ctx)) {
            return 1;
        }
        ctx->state = STATE_EMPTY;
        return 1;
    }

    if (msg_id == MSG_FULL_PAINT || msg_id == MSG_GET_FOCUS) {
        paint_all(ctx);
        return 1;
    }

    if (msg_id == MSG_CLOSE_WINDOW) {
        FN_MMIDEFAULT_AllowTurnOffBackLight(1);
        save_book_pos(ctx);
        epub_close(&ctx->book);
        os_free(ctx);
        return 1;
    }

    if ((msg_id & 0xFB00) == 0xFA00) {
        int is_long = (hi == MSG_KEY_LONG_BASE) ? 1 : 0;
        handle_key(ctx, key, is_long);
        return 1;
    }

    return 0;
}

static uint32_t EpubWinProc(MMI_WIN_ID_T win_id, MMI_MESSAGE_ID_E msg_id, void *param);

static const MMI_WIN_TAB_ITEM_T epub_win_tab[3] = {
    { 0x0000F001u, (uint32_t)EpubWinProc },
    { 0x0000F002u, APP_WIN_ID },
    { 0x0000F030u, 0 }
};

void EpubReader_Open(void) {
    app_ctx_t *ctx = (app_ctx_t *)os_alloc(sizeof(app_ctx_t));
    if (!ctx) return;
    k_memset(ctx, 0, sizeof(*ctx));

    if (!FN_MMK_CreateWin(epub_win_tab, ctx)) {
        os_free(ctx);
    }
}

void EpubLabel_Fill(MMI_STRING_T *out) {
    static const uint16_t heb_name[10] = { 0x05E7, 0x05D5, 0x05E8, 0x05D0, 0x0020, 'E', 'P', 'U', 'B', 0 };
    static const uint16_t eng_name[12] = { 'E', 'P', 'U', 'B', ' ', 'R', 'e', 'a', 'd', 'e', 'r', 0 };

    MMI_STRING_T ls;
    k_memset(&ls, 0, sizeof(ls));
    FN_MMI_GetLabelTextByLang(0x40000019u, &ls);
    int is_heb = (ls.wstr_ptr && ls.wstr_len > 0 && ls.wstr_ptr[0] >= 0x0590 && ls.wstr_ptr[0] <= 0x05FF) ? 1 : 0;

    if (is_heb) {
        out->wstr_ptr = (uint16_t *)heb_name;
        out->wstr_len = 9;
    } else {
        out->wstr_ptr = (uint16_t *)eng_name;
        out->wstr_len = 11;
    }
    out->is_ucs2 = 0;
}
