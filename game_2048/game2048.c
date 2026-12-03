#include "..\epub_reader_v2\mocor_api.h"

#define APP_MAGIC   0x38343032u  /* "2048" */
#define WIN_ID_2048 0x00330078u
#define STATUS_H    18
#define LCD_W       240
#define LCD_H       320

#define RGB565(r,g,b) ((uint16_t)((((r)&0xF8)<<8)|(((g)&0xFC)<<3)|(((b)&0xF8)>>3)))

typedef struct {
    uint32_t magic;
    uint32_t win;
    void    *fb;
    uint32_t stride, lw, lh;
    uint8_t  bpp32;
    uint8_t  over;
    uint8_t  won;
    uint8_t  pad;
    uint32_t rng;
    uint32_t score;
    uint32_t best;
    uint16_t grid[4][4];
    uint16_t wbuf[32];
} g2048_t;

static void *g_alloc(uint32_t sz) { return FN_SCI_ALLOCA(sz, "g2048.c", 1); }
static void  g_free(void *p)      { if (p) FN_SCI_FREE(p, "g2048.c", 1); }

static void g_memset(void *d, uint8_t v, uint32_t n) {
    uint8_t *p = (uint8_t *)d;
    for (uint32_t i = 0; i < n; i++) p[i] = v;
}

static uint32_t xorshift(g2048_t *a) {
    uint32_t x = a->rng ? a->rng : 0x12345678u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    a->rng = x;
    return x;
}

static int get_fb(g2048_t *a) {
    uint32_t s = 0, w = 0, h = 0;
    void *fb = NULL;
    if (!FN_GUILCD_GetLayerInfo(LCD_DEV_MAIN, &s, &w, &h, &fb) || !fb || w < LCD_W || h < LCD_H || s < w) return 0;
    uint32_t fmt = FN_GUILCD_GetPixelFormat(LCD_DEV_MAIN);
    a->fb = fb; a->stride = s; a->lw = w; a->lh = h;
    a->bpp32 = (fmt == 0 || fmt == 9) ? 1 : 0;
    return 1;
}

static void fill(g2048_t *a, int x, int y, int w, int h, uint16_t c) {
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

static void draw_wstr(int x, int y, int w, int h, const uint16_t *ws, uint16_t len, uint16_t col, uint32_t font, uint32_t align) {
    if (!ws || !len || w <= 0 || h <= 0) return;
    if (y < STATUS_H) { h -= (STATUS_H - y); y = STATUS_H; }
    if (h <= 0) return;
    GUI_RECT_T r = { (int16_t)x, (int16_t)y, (int16_t)(x + w - 1), (int16_t)(y + h - 1) };
    MMI_STRING_T ms = { (uint16_t *)ws, len, 0 };
    GUISTR_STYLE_T st;
    g_memset(&st, 0, sizeof(st));
    FN_GUISTR_STYLE_Init(&st, align, font, col);
    FN_GUISTR_DrawTextInRect(LCD_DEV_MAIN, &r, &r, &ms, &st, GUISTR_STATE_STD, -1);
}

static void draw_num(g2048_t *a, int x, int y, int w, int h, uint32_t v, uint16_t col, uint32_t font) {
    char buf[12];
    int n = 0;
    if (v == 0) buf[n++] = '0';
    else {
        char tmp[12]; int t = 0;
        while (v > 0 && t < 11) { tmp[t++] = (char)('0' + (v % 10)); v /= 10; }
        while (t > 0) buf[n++] = tmp[--t];
    }
    for (int i = 0; i < n; i++) a->wbuf[i] = (uint16_t)buf[i];
    draw_wstr(x, y, w, h, a->wbuf, (uint16_t)n, col, font, ALIGN_CENTER_VMID);
}

static void spawn_tile(g2048_t *a) {
    int empty[16][2], cnt = 0;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (a->grid[r][c] == 0) { empty[cnt][0] = r; empty[cnt][1] = c; cnt++; }
    if (cnt == 0) return;
    uint32_t k = xorshift(a) % (uint32_t)cnt;
    a->grid[empty[k][0]][empty[k][1]] = ((xorshift(a) % 10) == 0) ? 4 : 2;
}

static int has_moves(const g2048_t *a) {
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            uint16_t v = a->grid[r][c];
            if (v == 0) return 1;
            if (r + 1 < 4 && a->grid[r + 1][c] == v) return 1;
            if (c + 1 < 4 && a->grid[r][c + 1] == v) return 1;
        }
    return 0;
}

static void new_game(g2048_t *a) {
    g_memset(a->grid, 0, sizeof(a->grid));
    a->score = 0;
    a->over = 0;
    a->won = 0;
    spawn_tile(a);
    spawn_tile(a);
}

static int slide_line(uint16_t line[4], uint32_t *score, uint8_t *won) {
    uint16_t out[4] = {0, 0, 0, 0};
    int pos = 0, moved = 0;
    for (int i = 0; i < 4; i++) {
        if (line[i] != 0) out[pos++] = line[i];
    }
    for (int i = 0; i < 3; i++) {
        if (out[i] != 0 && out[i] == out[i + 1]) {
            out[i] *= 2;
            *score += out[i];
            if (out[i] == 2048) *won = 1;
            for (int j = i + 1; j < 3; j++) out[j] = out[j + 1];
            out[3] = 0;
        }
    }
    for (int i = 0; i < 4; i++) {
        if (line[i] != out[i]) moved = 1;
        line[i] = out[i];
    }
    return moved;
}

static void move_dir(g2048_t *a, int dir) {
    if (a->over) return;
    int moved = 0;
    for (int i = 0; i < 4; i++) {
        uint16_t ln[4];
        for (int j = 0; j < 4; j++) {
            if (dir == 0) ln[j] = a->grid[i][j];
            else if (dir == 1) ln[j] = a->grid[i][3 - j];
            else if (dir == 2) ln[j] = a->grid[j][i];
            else ln[j] = a->grid[3 - j][i];
        }
        if (slide_line(ln, &a->score, &a->won)) moved = 1;
        for (int j = 0; j < 4; j++) {
            if (dir == 0) a->grid[i][j] = ln[j];
            else if (dir == 1) a->grid[i][3 - j] = ln[j];
            else if (dir == 2) a->grid[j][i] = ln[j];
            else a->grid[3 - j][i] = ln[j];
        }
    }
    if (moved) {
        if (a->score > a->best) a->best = a->score;
        spawn_tile(a);
        if (!has_moves(a)) a->over = 1;
    }
}

static uint16_t tile_bg(uint16_t v) {
    switch (v) {
        case 0:    return RGB565(205, 193, 180);
        case 2:    return RGB565(238, 228, 218);
        case 4:    return RGB565(237, 224, 200);
        case 8:    return RGB565(242, 177, 121);
        case 16:   return RGB565(245, 149,  99);
        case 32:   return RGB565(246, 124,  95);
        case 64:   return RGB565(246,  94,  59);
        case 128:  return RGB565(237, 207, 114);
        case 256:  return RGB565(237, 204,  97);
        case 512:  return RGB565(237, 200,  80);
        case 1024: return RGB565(237, 197,  63);
        default:   return RGB565(237, 194,  46);
    }
}

static void render(g2048_t *a) {
    if (!get_fb(a)) return;
    fill(a, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, RGB565(250, 248, 239));

    /* Header */
    fill(a, 0, STATUS_H, LCD_W, 40, RGB565(187, 173, 160));
    static const uint16_t w_title[] = { '2','0','4','8' };
    draw_wstr(8, STATUS_H + 4, 64, 32, w_title, 4, RGB565(255,255,255), 22, ALIGN_LEFT_VMID);

    fill(a, 80, STATUS_H + 4, 72, 32, RGB565(143, 122, 102));
    draw_num(a, 80, STATUS_H + 8, 72, 24, a->score, RGB565(255,255,255), 16);

    fill(a, 160, STATUS_H + 4, 72, 32, RGB565(143, 122, 102));
    draw_num(a, 160, STATUS_H + 8, 72, 24, a->best, RGB565(255,230,150), 16);

    /* Board */
    int bx = 6, by = 64, bw = 228;
    fill(a, bx, by, bw, bw, RGB565(187, 173, 160));
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            int cx = bx + 4 + c * 56;
            int cy = by + 4 + r * 56;
            uint16_t v = a->grid[r][c];
            fill(a, cx, cy, 52, 52, tile_bg(v));
            if (v > 0) {
                uint16_t fg = (v <= 4) ? RGB565(119, 110, 101) : RGB565(255, 255, 255);
                uint32_t fsz = (v < 100) ? 22 : (v < 1000) ? 18 : 15;
                draw_num(a, cx, cy, 52, 52, v, fg, fsz);
            }
        }
    }

    /* Softkeys */
    fill(a, 0, 296, LCD_W, 24, RGB565(143, 122, 102));
    static const uint16_t w_new[]  = { 0x05D7, 0x05D3, 0x05E9 }; /* חדש */
    static const uint16_t w_exit[] = { 0x05D9, 0x05E6, 0x05D9, 0x05D0, 0x05D4 }; /* יציאה */
    draw_wstr(6, 296, 70, 24, w_new, 3, RGB565(255,255,255), 15, ALIGN_LEFT_VMID);
    draw_wstr(164, 296, 70, 24, w_exit, 5, RGB565(255,255,255), 15, ALIGN_RIGHT_VMID);

    if (a->over) {
        static const uint16_t w_over[] = { 'G','a','m','e',' ','O','v','e','r' };
        fill(a, 30, 150, 180, 44, RGB565(119, 110, 101));
        draw_wstr(30, 150, 180, 44, w_over, 9, RGB565(255,255,255), 20, ALIGN_CENTER_VMID);
    }

    GUI_RECT_T inv = { 0, STATUS_H, LCD_W - 1, LCD_H - 1 };
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, inv);
}

static uint32_t win_proc(uint32_t win, uint32_t msg, uint32_t param) {
    (void)param;
    g2048_t *a = (g2048_t *)FN_MMK_GetWinAddData(win);
    if (!a || a->magic != APP_MAGIC) return 0;

    if (msg == MSG_OPEN_WINDOW) {
        a->win = win;
        a->rng = win ^ 0xA5A55A5Au;
        new_game(a);
        FN_MMIDEFAULT_TurnOnBackLight();
        FN_MMIDEFAULT_AllowTurnOffBackLight(0);
        return 1;
    }
    if (msg == MSG_FULL_PAINT || msg == MSG_GET_FOCUS) {
        if (FN_MMK_IsFocusWin(win)) render(a);
        return 1;
    }
    if (msg == MSG_CLOSE_WINDOW) {
        FN_MMIDEFAULT_AllowTurnOffBackLight(1);
        a->magic = 0;
        g_free(a);
        return 1;
    }
    if ((msg & 0xFB00u) == 0xFA00u) {
        uint8_t k = (uint8_t)(msg & 0xFFu);
        if (k == KEY_RED) return 0;
        if (k == KEY_RIGHT || k == KEY_6) { move_dir(a, 1); render(a); return 1; }
        if (k == KEY_LEFT  || k == KEY_4) { move_dir(a, 0); render(a); return 1; }
        if (k == KEY_UP    || k == KEY_2) { move_dir(a, 2); render(a); return 1; }
        if (k == KEY_DOWN  || k == KEY_8) { move_dir(a, 3); render(a); return 1; }
        if (k == KEY_OK || k == KEY_5 || k == KEY_LSK || k == KEY_0) { new_game(a); render(a); return 1; }
        if (k == KEY_RSK) { FN_MMK_CloseWin(win); return 1; }
    }
    return 0;
}

void Game2048_Open(void) {
    g2048_t *a = (g2048_t *)g_alloc(sizeof(g2048_t));
    if (!a) return;
    g_memset(a, 0, sizeof(*a));
    a->magic = APP_MAGIC;

    static const uint32_t tab[8] = {
        0,                  /* is_parent */
        (uint32_t)win_proc, /* win_proc */
        WIN_ID_2048,        /* win_id */
        0, 0, 0, 0, 0
    };
    if (!FN_MMK_CreateWin((const void *)tab, a)) g_free(a);
}

void Game2048Label_Fill(uint32_t label_id, MMI_STRING_T *out) {
    (void)label_id;
    static const uint16_t w_name[] = { '2','0','4','8', 0 };
    if (out) { out->wstr_ptr = (uint16_t *)w_name; out->wstr_len = 4; out->is_ucs2 = 0; }
}
