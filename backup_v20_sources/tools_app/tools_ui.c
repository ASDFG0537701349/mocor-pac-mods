/*
 * "כלים" (Tools) category window for MOCOR (UMS9117), 240x320.
 *
 * A small launcher that groups the EPUB reader and the web browser under one
 * top-level menu entry.  Selecting a row closes this window and re-enters the
 * firmware menu dispatch hook with the target application's menu id, so the
 * target app starts exactly as if it had been picked from the main menu.
 *
 * No .data/.bss: all state lives in the heap context.
 */
#include "..\epub_reader_v2\mocor_api.h"

#define APP_MAGIC    0x544F4C53u /* "TOLS" */
#define WIN_ID_TOOLS 0x0033007Bu

#define LCD_W   240
#define LCD_H   320
#define STATUS_H 18

#define MENU_HOOK_PTR 0x88E6811Cu

#define MENU_EPUB    0x000B0B00u
#define MENU_BROWSER 0x000B0F60u  /* native Dorado via netapps; 0xB0E00 is the stock network-search item */

#define RGB565(r,g,b) ((uint16_t)((((r)&0xF8)<<8)|(((g)&0xFC)<<3)|((b)&0xF8)>>3))

typedef struct {
    uint32_t magic;
    uint32_t win;
    void    *fb;
    uint32_t stride, lw, lh;
    uint8_t  bpp32;
    uint8_t  sel;
    uint16_t wbuf[32];
} tools_t;

static void *t_alloc(uint32_t sz) { return FN_SCI_ALLOCA(sz, "tools.c", 1); }
static void  t_free(void *p)      { if (p) FN_SCI_FREE(p, "tools.c", 1); }
static void  t_memset(void *d, uint8_t v, uint32_t n) {
    volatile uint8_t *p = (volatile uint8_t *)d;
    while (n--) *p++ = v;
}

static int get_fb(tools_t *a) {
    uint32_t s = 0, w = 0, h = 0;
    void *fb = NULL;
    if (!FN_GUILCD_GetLayerInfo(LCD_DEV_MAIN, &s, &w, &h, &fb) ||
        !fb || w < LCD_W || h < LCD_H || s < w) return 0;
    uint32_t fmt = FN_GUILCD_GetPixelFormat(LCD_DEV_MAIN);
    a->fb = fb; a->stride = s; a->lw = w; a->lh = h;
    a->bpp32 = (fmt == 0 || fmt == 9) ? 1 : 0;
    return 1;
}

static void fill(tools_t *a, int x, int y, int w, int h, uint16_t c) {
    if (!a->fb) return;
    if (x < 0) { w += x; x = 0; }
    if (y < STATUS_H) { h -= (STATUS_H - y); y = STATUS_H; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > LCD_H) h = LCD_H - y;
    if (w <= 0 || h <= 0) return;
    if (a->bpp32) {
        uint32_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
        uint32_t c32 = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) |
                       (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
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

static void draw_wstr(int x, int y, int w, int h, const uint16_t *ws, uint16_t len,
                      uint16_t col, uint32_t font, uint32_t align) {
    if (!ws || !len || w <= 0 || h <= 0) return;
    if (y < STATUS_H) { h -= (STATUS_H - y); y = STATUS_H; }
    if (h <= 0) return;
    GUI_RECT_T r = { (int16_t)x, (int16_t)y, (int16_t)(x + w - 1), (int16_t)(y + h - 1) };
    MMI_STRING_T ms = { (uint16_t *)ws, len, 0 };
    GUISTR_STYLE_T st;
    t_memset(&st, 0, sizeof(st));
    FN_GUISTR_STYLE_Init(&st, align, font, col);
    FN_GUISTR_DrawTextInRect(LCD_DEV_MAIN, &r, &r, &ms, &st, GUISTR_STATE_STD, -1);
}

/* book glyph */
static void icon_book(tools_t *a, int x, int y, uint16_t c) {
    fill(a, x, y + 3, 3, 26, c);
    fill(a, x + 3, y, 15, 4, c);
    fill(a, x + 3, y + 4, 15, 22, c);
    fill(a, x + 6, y + 7, 9, 2, RGB565(255,255,255));
    fill(a, x + 6, y + 11, 9, 2, RGB565(255,255,255));
    fill(a, x + 6, y + 15, 6, 2, RGB565(255,255,255));
    fill(a, x + 18, y + 2, 2, 26, c);
}

/* globe glyph */
static void icon_globe(tools_t *a, int x, int y, uint16_t c) {
    int cx = x + 12, cy = y + 14, r = 11;
    for (int dy = -r; dy <= r; dy++) {
        int dx = 0;
        while ((dx + 1) * (dx + 1) + dy * dy <= r * r) dx++;
        fill(a, cx - dx, cy + dy, dx * 2 + 1, 1, c);
    }
    fill(a, cx - 1, cy - r, 2, 2 * r + 1, RGB565(255,255,255));
    fill(a, cx - r, cy - 1, 2 * r + 1, 2, RGB565(255,255,255));
}

static void render(tools_t *a) {
    if (!a->win || !FN_MMK_IsFocusWin(a->win)) return;
    if (!get_fb(a)) return;

    const uint16_t bg      = RGB565(240,238,232);
    const uint16_t bar     = RGB565(27,77,58);
    const uint16_t bar2    = RGB565(20,60,45);
    const uint16_t card    = RGB565(255,255,255);
    const uint16_t card_hi = RGB565(27,77,58);
    const uint16_t ink     = RGB565(32,38,34);
    const uint16_t ink_hi  = RGB565(255,255,255);
    const uint16_t sub     = RGB565(110,118,112);

    fill(a, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, bg);
    fill(a, 0, STATUS_H, LCD_W, 34, bar);
    fill(a, 0, STATUS_H + 32, LCD_W, 2, bar2);

    static const uint16_t wt[] = { 0x05DB, 0x05DC, 0x05D9, 0x05DD }; /* כלים */
    draw_wstr(10, STATUS_H, LCD_W - 20, 32, wt, 4, RGB565(255,255,255), 19, ALIGN_CENTER_VMID);

    static const uint16_t t0[] = { 0x05E7,0x05D5,0x05E8,0x05D0,' ',
                                   0x05E1,0x05E4,0x05E8,0x05D9,0x05DD };          /* קורא ספרים */
    static const uint16_t s0[] = { 'E','P','U','B',' ','R','e','a','d','e','r' };
    static const uint16_t t1[] = { 0x05D3,0x05E4,0x05D3,0x05E4,0x05DF,' ',
                                   0x05D0,0x05D9,0x05E0,0x05D8,0x05E8,0x05E0,0x05D8 }; /* דפדפן אינטרנט */
    static const uint16_t s1[] = { 'W','e','b',' ','B','r','o','w','s','e','r' };

    for (int i = 0; i < 2; i++) {
        int y = 74 + i * 92;
        int hi = (i == a->sel);
        fill(a, 12, y, 216, 78, hi ? card_hi : card);
        fill(a, 12, y, 4, 78, hi ? RGB565(255,200,80) : RGB565(200,205,198));
        if (i == 0) icon_book(a, 28, y + 24, hi ? ink_hi : RGB565(27,77,58));
        else        icon_globe(a, 28, y + 24, hi ? ink_hi : RGB565(27,77,58));
        draw_wstr(62, y + 12, 160, 30, i == 0 ? t0 : t1, i == 0 ? 10 : 13,
                  hi ? ink_hi : ink, 17, ALIGN_LEFT_VMID);
        draw_wstr(62, y + 44, 160, 22, i == 0 ? s0 : s1, 11,
                  hi ? RGB565(214,226,218) : sub, 12, ALIGN_LEFT_VMID);
    }

    fill(a, 0, 296, LCD_W, 24, bar);
    static const uint16_t w_open[] = { 0x05E4, 0x05EA, 0x05D7 };            /* פתח */
    static const uint16_t w_back[] = { 0x05D7, 0x05D6, 0x05D5, 0x05E8 };    /* חזור */
    draw_wstr(6, 296, 70, 24, w_open, 3, RGB565(255,255,255), 15, ALIGN_LEFT_VMID);
    draw_wstr(164, 296, 70, 24, w_back, 4, RGB565(255,255,255), 15, ALIGN_RIGHT_VMID);

    GUI_RECT_T inv = { 0, STATUS_H, LCD_W - 1, LCD_H - 1 };
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, inv);
}

/* re-enter the firmware menu dispatch chain with another app's menu id */
static void launch_app(uint32_t menu_id) {
    uint32_t hook = *(volatile uint32_t *)MENU_HOOK_PTR;
    if (!hook) return;
    uint32_t (*fn)(uint32_t, uint32_t, uint32_t) = (uint32_t (*)(uint32_t, uint32_t, uint32_t))hook;
    (void)fn(0, 0, menu_id);
}

static uint32_t win_proc(uint32_t win, uint32_t msg, uint32_t param) {
    (void)param;
    tools_t *a = (tools_t *)FN_MMK_GetWinAddData(win);
    if (!a || a->magic != APP_MAGIC) return 0;

    if (msg == MSG_OPEN_WINDOW) {
        a->win = win;
        a->sel = 0;
        FN_GUIWIN_SetStbState(win);
        FN_GUIWIN_SetSoftkeyDisplay(win, 2, 1);
        FN_GUIWIN_SetTitleDisplay(win, 1);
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
    if (msg == MSG_LOSE_FOCUS) { FN_MMIDEFAULT_AllowTurnOffBackLight(1); return 1; }
    if (msg == MSG_CLOSE_WINDOW) {
        FN_MMIDEFAULT_AllowTurnOffBackLight(1);
        a->magic = 0;
        t_free(a);
        return 1;
    }
    if ((msg & 0xFB00u) == 0xFA00u) {
        uint8_t k = (uint8_t)(msg & 0xFFu);
        if (k == KEY_RED) return 0;
        if (k == KEY_UP || k == KEY_2)   a->sel = (uint8_t)((a->sel + 1) & 1);
        else if (k == KEY_DOWN || k == KEY_8) a->sel = (uint8_t)((a->sel + 1) & 1);
        else if (k == KEY_RSK) { FN_MMK_CloseWin(win); return 1; }
        else if (k == KEY_OK || k == KEY_5 || k == KEY_LSK) {
            uint32_t id = (a->sel == 0) ? MENU_EPUB : MENU_BROWSER;
            FN_MMK_CloseWin(win);       /* ctx may die here - touch nothing after */
            launch_app(id);
            return 1;
        } else return 0;
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
        return 1;
    }
    return 0;
}

void Tools_Open(void) {
    tools_t *a = (tools_t *)t_alloc(sizeof(tools_t));
    if (!a) return;
    t_memset(a, 0, sizeof(*a));
    a->magic = APP_MAGIC;
    static const MMI_WIN_TAB_ITEM_T tab[3] = {
        { 0x0000F001u, (uint32_t)win_proc },
        { 0x0000F002u, WIN_ID_TOOLS },
        { 0x0000F030u, 0 }
    };
    if (!FN_MMK_CreateWin(tab, a)) { a->magic = 0; t_free(a); }
}

void ToolsLabel_Fill(MMI_STRING_T *out) {
    static const uint16_t w_name[] = { 0x05DB, 0x05DC, 0x05D9, 0x05DD, 0 }; /* כלים */
    if (out) { out->wstr_ptr = (uint16_t *)w_name; out->wstr_len = 4; out->is_ucs2 = 0; }
}
