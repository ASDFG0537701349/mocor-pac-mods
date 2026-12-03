/*
 * netapps v21 (UMS9117 / MOCOR_20A W20.46.4)
 *
 *  - Mobile data switch (Settings): MMIAPICONNECTION_Get/SetGPRSSwitchStatus,
 *    NV item 0xB, 0 = ON, anything else = OFF.  Label rebuilt from NV each paint.
 *  - Browser: reachable ONLY by dialling #0537701349#.  The Dorado Entry is
 *    gated (EntryGate) and only accepts a request carrying BROWSER_TOKEN.
 *    With mobile data OFF the browser is not opened; an alert says so.
 *  - Free-text search: text typed in the address bar that is not a URL is
 *    turned into  http://www.google.com/search?q=<UTF-8, percent-encoded>.
 *  - Bluetooth (ported from v18 fixes_patch): sniff timeout treats active A2DP
 *    streaming like SCO, so the link is not put to sniff mode mid-stream.
 *
 * No .data/.bss: the cave lives in the read-only firmware image.
 */
#include "..\epub_reader_v2\mocor_api.h"

#define FN_GPRS_GetSwitch   ((uint32_t (*)(void))0x88B2EAE7u)
#define FN_GPRS_SetSwitch   ((uint32_t (*)(uint32_t))0x88B2ED05u)
#define FN_BROWSER_Entry    ((uint32_t (*)(void *))0x88678D0Bu)
#define FN_MMK_GetFocusWin  ((uint32_t (*)(void))0x88365209u)
#define FN_MMISET_GetLang   ((uint32_t (*)(void))0x883665BFu)
#define FN_PUB_AlertText    ((void (*)(uint32_t))0x88B47CC5u)      /* alert window by text id */
#define FN_BRW_AccessPage   ((uint32_t (*)(void *, const char *, uint32_t))0x880A62A7u)
#define FN_BtCheckSco       ((uint32_t (*)(void))0x880168E1u)
#define BT_A2DP_CTX         0x8171AEECu                            /* +0x3C: A2DP stream timer */

#define GPRS_SWITCH_ON   0u
#define GPRS_SWITCH_OFF  1u
#define LANG_HEBREW      18u
#define TXT_DATA_OFF     0x4000F007u

#define BROWSER_PARAM_WORDS 16
#define BROWSER_TOKEN_IDX   15                 /* +0x3C, beyond the fields Entry reads (<= +0x21) */
#define BROWSER_TOKEN       0x4E524257u        /* "WBRN" */

static int data_is_on(void) {
    return FN_GPRS_GetSwitch() == GPRS_SWITCH_ON;
}

/* ------------------------------------------------------------ data switch */
void NetData_Toggle(void) {
    (void)FN_GPRS_SetSwitch(data_is_on() ? GPRS_SWITCH_OFF : GPRS_SWITCH_ON);
    uint32_t win = FN_MMK_GetFocusWin();
    if (win) (void)FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
}

static void set_label(MMI_STRING_T *out, const uint16_t *s, uint16_t len) {
    if (!out) return;
    out->wstr_ptr = (uint16_t *)s;
    out->wstr_len = len;
    out->is_ucs2  = 0;
}

#define N(a) ((uint16_t)(sizeof(a) / sizeof((a)[0])))

/* נתונים ניידים: פועל / כבוי */
static const uint16_t he_on[]  = { 0x05E0,0x05EA,0x05D5,0x05E0,0x05D9,0x05DD,' ',
                                   0x05E0,0x05D9,0x05D9,0x05D3,0x05D9,0x05DD,':',' ',
                                   0x05E4,0x05D5,0x05E2,0x05DC };
static const uint16_t he_off[] = { 0x05E0,0x05EA,0x05D5,0x05E0,0x05D9,0x05DD,' ',
                                   0x05E0,0x05D9,0x05D9,0x05D3,0x05D9,0x05DD,':',' ',
                                   0x05DB,0x05D1,0x05D5,0x05D9 };
static const uint16_t en_on[]  = { 'M','o','b','i','l','e',' ','d','a','t','a',':',' ','O','n' };
static const uint16_t en_off[] = { 'M','o','b','i','l','e',' ','d','a','t','a',':',' ','O','f','f' };

void DataLabel_Fill(MMI_STRING_T *out) {
    int on = data_is_on();
    if (FN_MMISET_GetLang() == LANG_HEBREW) {
        if (on) set_label(out, he_on, N(he_on)); else set_label(out, he_off, N(he_off));
    } else {
        if (on) set_label(out, en_on, N(en_on)); else set_label(out, en_off, N(en_off));
    }
}

/* נתונים ניידים כבויים. יש להפעיל בהגדרות */
static const uint16_t he_dataoff[] = { 0x05E0,0x05EA,0x05D5,0x05E0,0x05D9,0x05DD,' ',
    0x05E0,0x05D9,0x05D9,0x05D3,0x05D9,0x05DD,' ',0x05DB,0x05D1,0x05D5,0x05D9,0x05D9,0x05DD,'.',' ',
    0x05D9,0x05E9,' ',0x05DC,0x05D4,0x05E4,0x05E2,0x05D9,0x05DC,' ',
    0x05D1,0x05D4,0x05D2,0x05D3,0x05E8,0x05D5,0x05EA };
static const uint16_t en_dataoff[] = { 'M','o','b','i','l','e',' ','d','a','t','a',' ','i','s',' ',
    'o','f','f','.',' ','T','u','r','n',' ','i','t',' ','o','n',' ','i','n',' ',
    'S','e','t','t','i','n','g','s','.' };

void DataOffLabel_Fill(MMI_STRING_T *out) {
    if (FN_MMISET_GetLang() == LANG_HEBREW) set_label(out, he_dataoff, N(he_dataoff));
    else set_label(out, en_dataoff, N(en_dataoff));
}

/* ------------------------------------------------------------ browser */
static void browser_open_url(const char *url) {
    volatile uint32_t p[BROWSER_PARAM_WORDS];
    for (int i = 0; i < BROWSER_PARAM_WORDS; i++) p[i] = 0;
    if (url && url[0]) {
        p[2] = 1;                              /* type 1: open URL */
        p[5] = (uint32_t)url;                  /* [r4, #20] */
    } else {
        p[2] = 0;                              /* type 0: start page / refocus */
    }
    p[BROWSER_TOKEN_IDX] = BROWSER_TOKEN;
    (void)FN_BROWSER_Entry((void *)p);
}

static void browser_open_authorised(void) { browser_open_url(NULL); }

/* Called by EntryGate with Entry's parameter.  Byte reads: SCTLR.A = 1 and
 * other callers' parameter blocks are not guaranteed to be word aligned. */
uint32_t Entry_Permit(void *param) {
    if (!param) return 0;
    volatile uint8_t *t = (volatile uint8_t *)param + 4u * BROWSER_TOKEN_IDX;
    uint32_t v = (uint32_t)t[0] | ((uint32_t)t[1] << 8) | ((uint32_t)t[2] << 16) | ((uint32_t)t[3] << 24);
    if (v != BROWSER_TOKEN) return 0;
    t[0] = 0; t[1] = 0; t[2] = 0; t[3] = 0;   /* single use */
    return 1;
}

static const char DIAL_CODE[] = "#0537701349#";

#define DIAL_WIN_ID 0x00330079u
#define DIAL_MAGIC  0x4449414Cu
#define RGB16(r,g,b) ((uint16_t)((((r)&0xF8)<<8)|(((g)&0xFC)<<3)|(((b)&0xF8)>>3)))

typedef struct {
    uint32_t magic, win;
    void    *fb;
    uint32_t stride;
    uint8_t  bpp32, sel, scr, eng, mode, key, tap, qlen;
    uint16_t qw[32];
    char     qu8[96];
    char     url[384];
} dial_app_t;

static void d_fill(dial_app_t *a, int x, int y, int w, int h, uint16_t c) {
    if (!a->fb || w <= 0 || h <= 0) return;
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

static void d_text(int x, int y, int w, int h, const uint16_t *ws, uint16_t len, uint16_t col, uint32_t font, uint32_t align) {
    GUI_RECT_T r = { (int16_t)x, (int16_t)y, (int16_t)(x + w - 1), (int16_t)(y + h - 1) };
    MMI_STRING_T ms = { (uint16_t *)ws, len, 0 };
    GUISTR_STYLE_T st;
    for (uint32_t i = 0; i < sizeof(st); i++) ((volatile uint8_t *)&st)[i] = 0;
    FN_GUISTR_STYLE_Init(&st, align, font, col);
    FN_GUISTR_DrawTextInRect(LCD_DEV_MAIN, &r, &r, &ms, &st, GUISTR_STATE_STD, -1);
}

static const char *const ENG_PREFIX[4] = {
    "http://frogfind.com/?q=",
    "https://lite.duckduckgo.com/lite/?q=",
    "https://he.m.wikipedia.org/w/index.php?search=",
    "http://www.google.com/search?q="
};

static void build_search_with(const char *prefix, const char *in, uint32_t n, char *o);

static uint16_t c_to_w(uint8_t c) { return c >= 0xD0u ? (uint16_t)(0x0500u | c) : (uint16_t)c; }

static void d_text_c(dial_app_t *a, int x, int y, int w, int h, const char *s, uint16_t col, uint32_t font, uint32_t align) {
    uint16_t n = 0;
    while (s[n] && n < 24) { a->url[n * 2] = 0; ((uint16_t *)a->qu8)[n] = c_to_w((uint8_t)s[n]); n++; }
    d_text(x, y, w, h, (const uint16_t *)a->qu8, n, col, font, align);
}

static void d_render(dial_app_t *a) {
    static const uint16_t t_hdr[] = { 0x05EA,0x05E4,0x05E8,0x05D9,0x05D8,' ',0x05DE,0x05D4,0x05D9,0x05E8 }; /* תפריט מהיר */
    static const uint16_t t_brw[] = { '1','.',' ',0x05E4,0x05EA,0x05D7,' ',0x05D3,0x05E4,0x05D3,0x05E4,0x05DF }; /* 1. פתח דפדפן */
    static const uint16_t t_fnd[] = { '2','.',' ',0x05D7,0x05D9,0x05E4,0x05D5,0x05E9,' ',0x05DE,0x05D4,0x05D9,0x05E8 }; /* 2. חיפוש מהיר */
    static const uint16_t t_shd[] = { 0x05D7,0x05D9,0x05E4,0x05D5,0x05E9,' ',0x05D1,0x05D3,0x05E4,0x05D3,0x05E4,0x05DF }; /* חיפוש בדפדפן */
    static const uint16_t t_ok[]  = { 0x05D1,0x05D7,0x05E8 }; /* בחר */
    static const uint16_t t_go[]  = { 0x05D7,0x05E4,0x05E9 }; /* חפש */
    static const uint16_t t_bk[]  = { 0x05D7,0x05D6,0x05D5,0x05E8 }; /* חזור */
    static const uint16_t t_cok[] = { 0x05D0,0x05D9,0x05E9,0x05D5,0x05E8 }; /* אישור (centre key = left soft key) */
    static const char *const e_names[4] = { "FrogFind", "DuckDuckGo", "\xD5\xD9\xE7\xD9\xE4\xD3\xD9\xD4", "Google" };
    static const char *const m_names[3] = { "\xD0\xD1\xD2", "ABC", "123" };
    uint32_t s = 0, w = 0, h = 0; void *fb = 0;
    if (!a->win || !FN_MMK_IsFocusWin(a->win) || !FN_GUILCD_GetLayerInfo(LCD_DEV_MAIN, &s, &w, &h, &fb) || !fb) return;
    uint32_t fmt = FN_GUILCD_GetPixelFormat(LCD_DEV_MAIN);
    a->fb = fb; a->stride = s; a->bpp32 = (fmt == 0 || fmt == 9);

    d_fill(a, 0, 18, 240, 278, RGB16(242,240,235));
    d_fill(a, 0, 18, 240, 32, RGB16(45,85,140));
    if (a->scr == 0) {
        d_text(0, 18, 240, 32, t_hdr, N(t_hdr), 0xFFFFu, 18, ALIGN_CENTER_VMID);
        d_fill(a, 10, 66, 220, 42, a->sel == 0 ? RGB16(45,85,140) : RGB16(225,222,215));
        d_text(18, 66, 204, 42, t_brw, N(t_brw), a->sel == 0 ? 0xFFFFu : RGB16(30,30,30), 16, ALIGN_RIGHT_VMID);

        d_fill(a, 10, 118, 220, 42, a->sel == 1 ? RGB16(45,85,140) : RGB16(225,222,215));
        d_text(18, 118, 204, 42, t_fnd, N(t_fnd), a->sel == 1 ? 0xFFFFu : RGB16(30,30,30), 16, ALIGN_RIGHT_VMID);

        int on = data_is_on();
        d_fill(a, 10, 170, 220, 42, a->sel == 2 ? RGB16(45,85,140) : RGB16(225,222,215));
        d_text(18, 170, 204, 42, on ? he_on : he_off, on ? N(he_on) : N(he_off), a->sel == 2 ? 0xFFFFu : RGB16(30,30,30), 16, ALIGN_RIGHT_VMID);
    } else {
        d_text(0, 18, 240, 32, t_shd, N(t_shd), 0xFFFFu, 18, ALIGN_CENTER_VMID);
        d_fill(a, 10, 60, 220, 32, RGB16(225,222,215));
        d_text_c(a, 16, 60, 150, 32, e_names[a->eng], RGB16(30,30,30), 15, ALIGN_LEFT_VMID);
        d_text_c(a, 170, 60, 54, 32, m_names[a->mode % 3], RGB16(45,85,140), 14, ALIGN_RIGHT_VMID);

        d_fill(a, 10, 102, 220, 38, RGB16(45,85,140));
        d_fill(a, 12, 104, 216, 34, 0xFFFFu);
        if (a->qlen > 0) d_text(16, 104, 208, 34, a->qw, a->qlen, RGB16(20,20,20), 16, a->mode == 0 ? ALIGN_RIGHT_VMID : ALIGN_LEFT_VMID);
    }
    d_fill(a, 0, 296, 240, 24, RGB16(45,85,140));
    d_text(6, 296, 76, 24, a->scr ? t_go : t_ok, a->scr ? N(t_go) : N(t_ok), 0xFFFFu, 16, ALIGN_LEFT_VMID);
    d_fill(a, 86, 303, 10, 10, 0xFFFFu);                                 /* small square = the centre key */
    d_fill(a, 88, 305, 6, 6, RGB16(45,85,140));
    d_text(98, 296, 60, 24, t_cok, N(t_cok), 0xFFFFu, 14, ALIGN_CENTER_VMID);
    d_text(158, 296, 76, 24, t_bk, N(t_bk), 0xFFFFu, 16, ALIGN_RIGHT_VMID);
    GUI_RECT_T inv = { 0, 18, 239, 319 };
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, inv);
}

static void launch_search(dial_app_t *a) {
    if (!data_is_on()) { FN_PUB_AlertText(TXT_DATA_OFF); return; }
    uint32_t ulen = 0;
    for (uint8_t i = 0; i < a->qlen && ulen + 3 < sizeof(a->qu8); i++) {
        uint16_t c = a->qw[i];
        if (c < 0x80) a->qu8[ulen++] = (char)c;
        else { a->qu8[ulen++] = (char)(0xC0 | (c >> 6)); a->qu8[ulen++] = (char)(0x80 | (c & 0x3F)); }
    }
    a->qu8[ulen] = 0;
    build_search_with(ENG_PREFIX[a->eng & 3], a->qu8, ulen, a->url);
    FN_MMK_CloseWin(a->win);
    browser_open_url(a->url);
}

static uint32_t dial_win_proc(uint32_t win, uint32_t msg, uint32_t param) {
    (void)param;
    dial_app_t *a = (dial_app_t *)FN_MMK_GetWinAddData(win);
    if (!a || a->magic != DIAL_MAGIC) return 0;
    if (msg == MSG_OPEN_WINDOW) {
        a->win = win;
        FN_GUIWIN_SetStbState(win);
        FN_GUIWIN_SetSoftkeyDisplay(win, 2, 1);
        FN_GUIWIN_SetTitleDisplay(win, 1);
        return 1;
    }
    if (msg == MSG_FULL_PAINT || msg == MSG_GET_FOCUS) { d_render(a); return 1; }
    if (msg == MSG_CLOSE_WINDOW) { a->magic = 0; FN_SCI_FREE(a, "netapps", 3); return 1; }
    if ((msg & 0xFB00u) == 0xFA00u) {
        uint8_t k = (uint8_t)(msg & 0xFFu);
        if (k == KEY_WEB) k = KEY_OK;
        if (k == KEY_RED) return 0;
        if (a->scr == 0) {
            if (k == KEY_RSK) { FN_MMK_CloseWin(win); return 1; }
            if (k == KEY_UP || k == KEY_2) a->sel = (uint8_t)((a->sel + 2) % 3);
            else if (k == KEY_DOWN || k == KEY_8) a->sel = (uint8_t)((a->sel + 1) % 3);
            else if (k == KEY_OK || k == KEY_LSK || k == KEY_5) {
                if (a->sel == 0) {
                    if (data_is_on()) { FN_MMK_CloseWin(win); browser_open_authorised(); return 1; }
                    FN_PUB_AlertText(TXT_DATA_OFF);
                } else if (a->sel == 1) {
                    a->scr = 1; a->key = 0;
                } else {
                    (void)FN_GPRS_SetSwitch(data_is_on() ? GPRS_SWITCH_OFF : GPRS_SWITCH_ON);
                }
            }
        } else {
            if (k == KEY_RSK) { a->scr = 0; }
            else if (k == KEY_OK || k == KEY_LSK) { if (a->qlen > 0) { launch_search(a); return 1; } }
            else if (k == KEY_UP || k == KEY_DOWN) { a->eng = (uint8_t)((a->eng + (k == KEY_UP ? 3 : 1)) & 3); a->key = 0; }
            else if (k == KEY_STAR) { a->mode = (uint8_t)((a->mode + 1) % 3); a->key = 0; }
            else if (k == KEY_HASH) { if (a->qlen > 0) a->qlen--; a->key = 0; }
            else if (k == KEY_RIGHT) { a->key = 0; }
            else if (k == KEY_0) { a->key = 0; if (a->qlen < 30) a->qw[a->qlen++] = (a->mode == 2) ? '0' : ' '; }
            else if (k >= KEY_1 && k <= KEY_9) {
                int d = (int)(k - KEY_1);
                if (a->mode == 2) {
                    a->key = 0; if (a->qlen < 30) a->qw[a->qlen++] = (uint16_t)('1' + d);
                } else {
                    static const char *const en_map[9] = { "1.,", "abc", "def", "ghi", "jkl", "mno", "pqrs", "tuv", "wxyz" };
                    static const char *const he_map[9] = {
                        ".,1", "\xD3\xD4\xD5", "\xD0\xD1\xD2", "\xDE\xDD\xE0\xDF", "\xD9\xDB\xDA\xDC",
                        "\xD6\xD7\xD8", "\xE8\xE9\xEA", "\xE6\xE5\xE7", "\xE1\xE2\xE4\xE3"
                    };
                    const char *m = (a->mode == 0) ? he_map[d] : en_map[d];
                    int len = 0; while (m[len]) len++;
                    if (a->key == k && a->qlen > 0) {
                        a->tap = (uint8_t)((a->tap + 1) % len);
                        a->qw[a->qlen - 1] = c_to_w((uint8_t)m[a->tap]);
                    } else if (a->qlen < 30) {
                        a->key = k; a->tap = 0;
                        a->qw[a->qlen++] = c_to_w((uint8_t)m[0]);
                    }
                }
            }
        }
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
        return 1;
    }
    return 0;
}

static void open_dial_menu(void) {
    dial_app_t *a = (dial_app_t *)FN_SCI_ALLOCA(sizeof(dial_app_t), "netapps", 4);
    if (!a) {
        if (data_is_on()) browser_open_authorised();
        else FN_PUB_AlertText(TXT_DATA_OFF);
        return;
    }
    for (uint32_t i = 0; i < sizeof(*a); i++) ((volatile uint8_t *)a)[i] = 0;
    a->magic = DIAL_MAGIC;
    static const MMI_WIN_TAB_ITEM_T tab[3] = {
        { 0x0000F001u, (uint32_t)dial_win_proc },
        { 0x0000F002u, DIAL_WIN_ID },
        { 0x0000F030u, 0 }
    };
    if (!FN_MMK_CreateWin(tab, a)) { a->magic = 0; FN_SCI_FREE(a, "netapps", 5); }
}

/* Called by DialHook for every special-code lookup of the dialer. */
uint32_t Dial_Match(const char *s, uint32_t len) {
    const uint32_t n = sizeof(DIAL_CODE) - 1u;
    if (!s || (len & 0xFFu) != n) return 0;
    for (uint32_t i = 0; i < n; i++)
        if (s[i] != DIAL_CODE[i]) return 0;
    open_dial_menu();
    return 1;
}

/* ------------------------------------------------------------ free-text search */
static const char SEARCH_PREFIX[] = "http://www.google.com/search?q=";
#define SEARCH_MAX_IN 400u

static int is_url_like(const char *u, uint32_t n) {
    int dot = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t c = (uint8_t)u[i];
        if (c <= ' ' || c >= 0x80) return 0;     /* spaces / non-ASCII: text */
        if (c == '.') dot = 1;
        if (c == ':') return 1;                  /* scheme (http:, wtai:, mailto:) or host:port */
    }
    if (dot && u[0] != '.' && u[n - 1] != '.') return 1;
    return 0;
}

static char hexd(uint32_t v) { v &= 15u; return (char)(v < 10u ? '0' + v : 'A' + v - 10u); }

static uint32_t put_pct(char *o, uint32_t k, uint8_t b) {
    o[k++] = '%'; o[k++] = hexd(b >> 4); o[k++] = hexd(b); return k;
}

/* length of a valid UTF-8 sequence at s (2..4), or 0 */
static uint32_t utf8_seq(const uint8_t *s, uint32_t left) {
    uint32_t need;
    if (s[0] >= 0xC2 && s[0] <= 0xDF) need = 2;
    else if (s[0] >= 0xE0 && s[0] <= 0xEF) need = 3;
    else if (s[0] >= 0xF0 && s[0] <= 0xF4) need = 4;
    else return 0;
    if (need > left) return 0;
    for (uint32_t i = 1; i < need; i++) if ((s[i] & 0xC0) != 0x80) return 0;
    return need;
}

/* out must hold prefix + 9 * n bytes */
static void build_search_with(const char *prefix, const char *in, uint32_t n, char *o) {
    uint32_t k = 0;
    for (uint32_t i = 0; prefix[i]; i++) o[k++] = prefix[i];
    const uint8_t *s = (const uint8_t *)in;
    while (n && s[0] == ' ') { s++; n--; }
    while (n && s[n - 1] == ' ') n--;
    for (uint32_t i = 0; i < n; ) {
        uint8_t c = s[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') { o[k++] = (char)c; i++; continue; }
        if (c == ' ') { o[k++] = '+'; i++; continue; }
        if (c < 0x80) { k = put_pct(o, k, c); i++; continue; }
        uint32_t q = utf8_seq(s + i, n - i);
        if (q) { for (uint32_t j = 0; j < q; j++) k = put_pct(o, k, s[i + j]); i += q; continue; }
        if (c >= 0xD0 && c <= 0xEA) {          /* low byte of U+05D0..U+05EA (Hebrew letters) */
            k = put_pct(o, k, 0xD7); k = put_pct(o, k, (uint8_t)(0x90 + (c - 0xD0)));
        } else {                               /* Latin-1 */
            k = put_pct(o, k, (uint8_t)(0xC0 | (c >> 6))); k = put_pct(o, k, (uint8_t)(0x80 | (c & 0x3F)));
        }
        i++;
    }
    o[k] = 0;
}

/* Replaces the only call of BRW_AccessPage(instance, url, arg). */
uint32_t SearchWrap(void *inst, const char *url, uint32_t arg) {
    if (!url || !url[0]) return FN_BRW_AccessPage(inst, url, arg);
    uint32_t n = 0;
    while (url[n] && n <= SEARCH_MAX_IN) n++;
    if (n > SEARCH_MAX_IN || is_url_like(url, n)) return FN_BRW_AccessPage(inst, url, arg);

    uint32_t cap = sizeof(SEARCH_PREFIX) + 9u * n + 1u;
    char *buf = (char *)FN_SCI_ALLOCA(cap, "netapps", 1);
    if (!buf) return FN_BRW_AccessPage(inst, url, arg);
    build_search_with(SEARCH_PREFIX, url, n, buf);
    uint32_t r = FN_BRW_AccessPage(inst, buf, arg);   /* AccessPage copies the URI */
    FN_SCI_FREE(buf, "netapps", 2);
    return r;
}

/* ------------------------------------------------------------ Bluetooth (v18) */
uint32_t BtCheckScoOrA2dp(void) {
    if (FN_BtCheckSco()) return 1u;
    return (*(volatile uint32_t *)(BT_A2DP_CTX + 0x3Cu) != 0u) ? 1u : 0u;
}
