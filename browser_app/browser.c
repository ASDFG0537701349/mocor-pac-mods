#include "../epub_reader_v2/mocor_api.h"

#define APP_MAGIC      0x42524F57u  /* "BROW" */
#define WIN_ID_BROWSER 0x0033007Au
#define STATUS_H       18
#define LCD_W          240
#define LCD_H          320

#define KEYMSG_MASK    0xFB00u
#define KEYMSG_VALUE   0xFA00u

#define RGB565(r,g,b) ((uint16_t)((((r)&0xF8)<<8)|(((g)&0xFC)<<3)|(((b)&0xF8)>>3)))
#define FN_MMIAPICONNECTION_GetGPRSSwitchStatus ((uint32_t (*)(void))0x88b2eae7u)

#define ARRAY_LEN(a)   ((int)(sizeof(a) / sizeof((a)[0])))

#define COL_BG        RGB565(245, 247, 250)
#define COL_ACCENT    RGB565( 30, 100, 190)
#define COL_WHITE     RGB565(255, 255, 255)
#define COL_TEXT      RGB565( 25,  25,  25)
#define COL_ITEM_BG   RGB565(225, 232, 240)
#define COL_OK        RGB565( 20, 130,  40)
#define COL_ERR       RGB565(190,  40,  40)
#define COL_STATUS    RGB565( 50,  60,  80)

#define MARGIN_X      10
#define CONTENT_W     (LCD_W - 2 * MARGIN_X)
#define HEADER_H      32
#define GPRS_Y        54
#define URLBOX_Y      78
#define URLBOX_H      32
#define ITEMS_Y       122
#define ITEM_H        36
#define ITEM_STEP     42
#define STATUSMSG_Y   256
#define SOFTKEY_H     24
#define SOFTKEY_Y     (LCD_H - SOFTKEY_H)

#define WBUF_LEN      80
#define MSG_LEN       80

typedef struct {
    const char *title;
    const char *url;
} item_t;

static const item_t g_items[] = {
    { "Google",       "google.com"    },
    { "Wikipedia",    "wikipedia.org" },
    { "Waze",         "waze.com"      },
    { "TheMarker",    "themarker.co.il"},
    { "Yad2 Jobs",    "yad2.co.il"     },
    { "Zman",         "zman.com"       },
    { "Hayom",        "hayom.co.il"    },
    { "Merkava",      "merkava.co.il" },
    { "Internet",     NULL             },
    { "Check GPRS",   NULL             },
};
#define ITEM_COUNT ((int)(sizeof(g_items) / sizeof(g_items[0])))

typedef struct {
    uint32_t magic;
    uint32_t win;
    void    *fb;
    uint32_t stride, lw, lh;
    uint8_t  bpp32;
    uint8_t  gprs_on;
    uint8_t  sel;
    uint8_t  reserved;
    uint16_t wbuf[WBUF_LEN];
    char     status_msg[MSG_LEN];
} browser_t;

static void *b_alloc(uint32_t sz) { return FN_SCI_ALLOCA(sz, "browser.c", __LINE__); }
static void  b_free(void *p)      { if (p) FN_SCI_FREE(p, "browser.c", __LINE__); }

static void b_memset(void *d, uint8_t v, uint32_t n) {
    volatile uint8_t *p = (volatile uint8_t *)d;
    while (n--) *p++ = v;
}

static void b_strlcat(char *dst, const char *src, uint32_t cap) {
    uint32_t i = 0;
    if (!cap) return;
    while (i < cap - 1 && dst[i]) i++;
    while (i < cap - 1 && *src) dst[i++] = *src++;
    dst[i] = 0;
}

static void set_status(browser_t *a, const char *s1, const char *s2) {
    a->status_msg[0] = 0;
    b_strlcat(a->status_msg, s1, sizeof(a->status_msg));
    if (s2) b_strlcat(a->status_msg, s2, sizeof(a->status_msg));
}

static void refresh_gprs(browser_t *a) {
    a->gprs_on = (uint8_t)(FN_MMIAPICONNECTION_GetGPRSSwitchStatus() ? 1 : 0);
}

static int get_fb(browser_t *a) {
    uint32_t s = 0, w = 0, h = 0;
    void *fb = NULL;
    if (!FN_GUILCD_GetLayerInfo(LCD_DEV_MAIN, &s, &w, &h, &fb) || !fb ||
        w < LCD_W || h < LCD_H || s < w) {
        a->fb = NULL;
        return 0;
    }
    uint32_t fmt = FN_GUILCD_GetPixelFormat(LCD_DEV_MAIN);
    a->fb = fb; a->stride = s; a->lw = w; a->lh = h;
    a->bpp32 = (fmt == 0 || fmt == 9) ? 1 : 0;
    return 1;
}

static void fill(browser_t *a, int x, int y, int w, int h, uint16_t c) {
    if (!a->fb) return;
    if (x < 0) { w += x; x = 0; }
    if (y < STATUS_H) { h -= (STATUS_H - y); y = STATUS_H; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > LCD_H) h = LCD_H - y;
    if (w <= 0 || h <= 0) return;

    if (a->bpp32) {
        uint32_t r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
        uint32_t c32 = 0xFF000000u
                     | (((r << 3) | (r >> 2)) << 16)
                     | (((g << 2) | (g >> 4)) << 8)
                     |  ((b << 3) | (b >> 2));
        uint32_t *row = (uint32_t *)a->fb + (uint32_t)y * a->stride + (uint32_t)x;
        for (int yy = 0; yy < h; yy++, row += a->stride)
            for (int xx = 0; xx < w; xx++) row[xx] = c32;
    } else {
        uint16_t *row = (uint16_t *)a->fb + (uint32_t)y * a->stride + (uint32_t)x;
        for (int yy = 0; yy < h; yy++, row += a->stride)
            for (int xx = 0; xx < w; xx++) row[xx] = c;
    }
}

static void draw_wstr(int x, int y, int w, int h, const uint16_t *ws, uint16_t len,
                      uint16_t col, uint32_t font, uint32_t align) {
    if (!ws || !len) return;
    if (x < 0) { w += x; x = 0; }
    if (y < STATUS_H) { h -= (STATUS_H - y); y = STATUS_H; }
    if (x + w > LCD_W) w = LCD_W - x;
    if (y + h > LCD_H) h = LCD_H - y;
    if (w <= 0 || h <= 0) return;

    GUI_RECT_T r = { (int16_t)x, (int16_t)y, (int16_t)(x + w - 1), (int16_t)(y + h - 1) };
    MMI_STRING_T ms = { (uint16_t *)ws, len, 0 };

    GUISTR_STYLE_T st;
    b_memset(&st, 0, sizeof(st));
    FN_GUISTR_STYLE_Init(&st, align, font, col);
    FN_GUISTR_DrawTextInRect(LCD_DEV_MAIN, &r, &r, &ms, &st, GUISTR_STATE_STD, -1);
}

static void draw_ascii(browser_t *a, int x, int y, int w, int h, const char *s,
                       uint16_t col, uint32_t font, uint32_t align) {
    int n = 0;
    if (!s) return;
    while (s[n] && n < WBUF_LEN) { a->wbuf[n] = (uint8_t)s[n]; n++; }
    draw_wstr(x, y, w, h, a->wbuf, (uint16_t)n, col, font, align);
}

static const char *current_url(const browser_t *a) {
    const char *u = g_items[a->sel].url;
    return u ? u : "google.com";
}

static void render(browser_t *a) {
    if (!a->win || !FN_MMK_IsFocusWin(a->win)) return;
    if (!get_fb(a)) return;

    fill(a, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, COL_BG);

    fill(a, 0, STATUS_H, LCD_W, HEADER_H, COL_ACCENT);
    static const uint16_t wt[] = { 0x05D3,0x05E4,0x05D3,0x05E4,0x05DF };
    draw_wstr(8, STATUS_H, LCD_W - 16, HEADER_H, wt, ARRAY_LEN(wt), COL_WHITE, 18, ALIGN_CENTER_VMID);

    draw_ascii(a, MARGIN_X, GPRS_Y, CONTENT_W, 20,
               a->gprs_on ? "GPRS Data: ON" : "GPRS Data: OFF",
               a->gprs_on ? COL_OK : COL_ERR, 14, ALIGN_LEFT_VMID);

    fill(a, MARGIN_X, URLBOX_Y, CONTENT_W, URLBOX_H, COL_WHITE);
    draw_ascii(a, MARGIN_X + 4, URLBOX_Y + 2, CONTENT_W - 8, URLBOX_H - 4,
               current_url(a), RGB565(30,30,30), 15, ALIGN_LEFT_VMID);

    for (int i = 0; i < ITEM_COUNT; i++) {
        int y = ITEMS_Y + i * ITEM_STEP;
        if (y >= STATUSMSG_Y) break;      /* keep clear of the status line */
        int on = (i == a->sel);
        fill(a, MARGIN_X, y, CONTENT_W, ITEM_H, on ? COL_ACCENT : COL_ITEM_BG);
        draw_ascii(a, MARGIN_X + 8, y, CONTENT_W - 16, ITEM_H, g_items[i].title,
                   on ? COL_WHITE : COL_TEXT, 16, ALIGN_CENTER_VMID);
    }

    if (a->status_msg[0])
        draw_ascii(a, MARGIN_X, STATUSMSG_Y, CONTENT_W, 32, a->status_msg, COL_STATUS, 13, ALIGN_CENTER_VMID);

    fill(a, 0, SOFTKEY_Y, LCD_W, SOFTKEY_H, COL_ACCENT);
    static const uint16_t w_go[]   = { 0x05E4,0x05EA,0x05D7 };
    static const uint16_t w_exit[] = { 0x05D9,0x05E6,0x05D9,0x05D0,0x05D4 };
    draw_wstr(6,   SOFTKEY_Y, 70, SOFTKEY_H, w_go,   ARRAY_LEN(w_go),   COL_WHITE, 15, ALIGN_LEFT_VMID);
    draw_wstr(164, SOFTKEY_Y, 70, SOFTKEY_H, w_exit, ARRAY_LEN(w_exit), COL_WHITE, 15, ALIGN_RIGHT_VMID);

    GUI_RECT_T inv = { 0, STATUS_H, LCD_W - 1, LCD_H - 1 };
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, inv);
}

static void do_action(browser_t *a) {
    refresh_gprs(a);
    const item_t *it = &g_items[a->sel];

    if (!a->gprs_on)
        set_status(a, "Enable Data in Settings", NULL);
    else if (it->url)
        set_status(a, "GPRS OK - ", it->url);
    else
        set_status(a, "GPRS Ready (SIM OK)", NULL);
}

static void move_sel(browser_t *a, int delta) {
    int s = (int)a->sel + delta;
    while (s < 0) s += ITEM_COUNT;
    a->sel = (uint8_t)(s % ITEM_COUNT);
    a->status_msg[0] = 0;
}

static uint32_t win_proc(uint32_t win, uint32_t msg, uint32_t param) {
    (void)param;
    browser_t *a = (browser_t *)FN_MMK_GetWinAddData(win);
    if (!a || a->magic != APP_MAGIC) return 0;

    if (msg == MSG_OPEN_WINDOW) {
        a->win = win;
        FN_GUIWIN_SetStbState(win);
        FN_GUIWIN_SetSoftkeyDisplay(win, 2, 1);
        FN_GUIWIN_SetTitleDisplay(win, 1);
        refresh_gprs(a);
        FN_MMIDEFAULT_TurnOnBackLight();
        FN_MMIDEFAULT_AllowTurnOffBackLight(0);
        return 1;
    }
    if (msg == MSG_GET_FOCUS) {
        refresh_gprs(a);
        FN_MMIDEFAULT_TurnOnBackLight();
        FN_MMIDEFAULT_AllowTurnOffBackLight(0);
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
        return 1;
    }
    if (msg == MSG_LOSE_FOCUS) { FN_MMIDEFAULT_AllowTurnOffBackLight(1); return 1; }
    if (msg == MSG_FULL_PAINT) {
        render(a);
        return 1;
    }
    if (msg == MSG_CLOSE_WINDOW) {
        FN_MMIDEFAULT_AllowTurnOffBackLight(1);
        a->magic = 0;
        b_free(a);
        return 1;
    }

    if ((msg & KEYMSG_MASK) == KEYMSG_VALUE) {
        uint8_t k = (uint8_t)(msg & 0xFFu);
        if (k == KEY_RED) return 0;
        if (k == KEY_RSK) { FN_MMK_CloseWin(win); return 1; }
        if (k == KEY_UP   || k == KEY_2) move_sel(a, -1);
        else if (k == KEY_DOWN || k == KEY_8) move_sel(a, +1);
        else if (k == KEY_OK || k == KEY_LSK || k == KEY_5) do_action(a);
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
        return 1;
    }
    return 0;
}

void Browser_Open(void) {
    browser_t *a = (browser_t *)b_alloc(sizeof(browser_t));
    if (!a) return;
    b_memset(a, 0, sizeof(*a));
    a->magic = APP_MAGIC;

    static const MMI_WIN_TAB_ITEM_T tab[3] = {
        { 0x0000F001u, (uint32_t)win_proc },
        { 0x0000F002u, WIN_ID_BROWSER },
        { 0x0000F030u, 0 }
    };
    if (!FN_MMK_CreateWin(tab, a)) {
        a->magic = 0;
        b_free(a);
    }
}

void BrowserLabel_Fill(MMI_STRING_T *out) {
    static const uint16_t w_name[] = { 0x05D3,0x05E4,0x05D3,0x05E4,0x05DF, 0 };
    if (out) {
        out->wstr_ptr = (uint16_t *)w_name;
        out->wstr_len = ARRAY_LEN(w_name) - 1;
        out->is_ucs2  = 0;
    }
}
