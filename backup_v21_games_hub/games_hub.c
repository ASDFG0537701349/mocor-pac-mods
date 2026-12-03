#include "..\epub_reader_v2\mocor_api.h"

#define APP_MAGIC    0x47414D45u  /* "GAME" */
#define WIN_ID_GAMES 0x00330078u
#define STATUS_H     18
#define LCD_W        240
#define LCD_H        320

#define RGB565(r,g,b) ((uint16_t)((((r)&0xF8)<<8)|(((g)&0xFC)<<3)|(((b)&0xF8)>>3)))

enum { GM_MENU = 0, GM_2048, GM_SNAKE, GM_TETRIS, GM_MINES };

typedef struct {
    uint32_t magic;
    uint32_t win;
    void    *fb;
    uint32_t stride, lw, lh;
    uint8_t  bpp32;
    uint8_t  mode;
    uint8_t  menu_sel;
    uint8_t  over;
    uint32_t rng;
    uint32_t score;
    uint32_t best[4];
    uint16_t wbuf[32];

    /* 2048 */
    uint16_t g2[4][4];

    /* Snake (16x16) */
    uint8_t  sn_x[256], sn_y[256];
    uint16_t sn_len;
    uint8_t  sn_dir;
    uint8_t  sn_fx, sn_fy;

    /* Tetris (10x18) */
    uint8_t  tt_b[18][10];
    int8_t   tt_x, tt_y;
    uint8_t  tt_t, tt_r, tt_next;
    uint16_t tt_lines;

    /* Minesweeper (8x8) */
    uint8_t  mn_v[8][8];
    uint8_t  mn_s[8][8];
    uint8_t  mn_cx, mn_cy, mn_win, mn_flags;
} games_t;

static void *g_alloc(uint32_t sz) { return FN_SCI_ALLOCA(sz, "games.c", 1); }
static void  g_free(void *p)      { if (p) FN_SCI_FREE(p, "games.c", 1); }
static void  g_memset(void *d, uint8_t v, uint32_t n) {
    volatile uint8_t *p = (volatile uint8_t *)d;
    while (n--) *p++ = v;
}

static uint32_t xorshift(games_t *a) {
    uint32_t x = a->rng ? a->rng : 0x12345678u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    a->rng = x;
    return x;
}

static int get_fb(games_t *a) {
    uint32_t s = 0, w = 0, h = 0;
    void *fb = NULL;
    if (!FN_GUILCD_GetLayerInfo(LCD_DEV_MAIN, &s, &w, &h, &fb) || !fb || w < LCD_W || h < LCD_H || s < w) return 0;
    uint32_t fmt = FN_GUILCD_GetPixelFormat(LCD_DEV_MAIN);
    a->fb = fb; a->stride = s; a->lw = w; a->lh = h;
    a->bpp32 = (fmt == 0 || fmt == 9) ? 1 : 0;
    return 1;
}

static void fill(games_t *a, int x, int y, int w, int h, uint16_t c) {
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

static void draw_num(games_t *a, int x, int y, int w, int h, uint32_t v, uint16_t col, uint32_t font) {
    char buf[12]; int n = 0;
    if (v == 0) buf[n++] = '0';
    else {
        char tmp[12]; int t = 0;
        while (v > 0 && t < 11) { tmp[t++] = (char)('0' + (v % 10)); v /= 10; }
        while (t > 0) buf[n++] = tmp[--t];
    }
    for (int i = 0; i < n; i++) a->wbuf[i] = (uint16_t)buf[i];
    draw_wstr(x, y, w, h, a->wbuf, (uint16_t)n, col, font, ALIGN_CENTER_VMID);
}

static void draw_bar_sk(games_t *a, const uint16_t *title, uint16_t tlen, uint16_t bg, uint16_t bar) {
    fill(a, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, bg);
    fill(a, 0, STATUS_H, LCD_W, 32, bar);
    draw_wstr(60, STATUS_H, LCD_W - 120, 32, title, tlen, RGB565(255,255,255), 18, ALIGN_CENTER_VMID);
    fill(a, 0, 296, LCD_W, 24, bar);
    static const uint16_t w_new[]  = { 0x05D7, 0x05D3, 0x05E9 };
    static const uint16_t w_back[] = { 0x05D7, 0x05D6, 0x05D5, 0x05E8 };
    draw_wstr(6, 296, 70, 24, w_new, 3, RGB565(255,255,255), 15, ALIGN_LEFT_VMID);
    draw_wstr(164, 296, 70, 24, w_back, 4, RGB565(255,255,255), 15, ALIGN_RIGHT_VMID);
}

/* ================= 2048 ================= */
static void g2_spawn(games_t *a) {
    int e[16][2], n = 0;
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) if (!a->g2[r][c]) { e[n][0] = r; e[n][1] = c; n++; }
    if (!n) return;
    uint32_t k = xorshift(a) % (uint32_t)n;
    a->g2[e[k][0]][e[k][1]] = ((xorshift(a) % 10) == 0) ? 4 : 2;
}
static void g2_init(games_t *a) {
    g_memset(a->g2, 0, sizeof(a->g2)); a->score = 0; a->over = 0;
    g2_spawn(a); g2_spawn(a);
}
static int g2_slide(uint16_t ln[4], uint32_t *sc) {
    uint16_t o[4] = {0,0,0,0}; int p = 0, m = 0;
    for (int i = 0; i < 4; i++) if (ln[i]) o[p++] = ln[i];
    for (int i = 0; i < 3; i++) if (o[i] && o[i] == o[i+1]) {
        o[i] *= 2; *sc += o[i];
        for (int j = i + 1; j < 3; j++) o[j] = o[j+1];
        o[3] = 0;
    }
    for (int i = 0; i < 4; i++) { if (ln[i] != o[i]) m = 1; ln[i] = o[i]; }
    return m;
}
static void g2_move(games_t *a, int d) {
    if (a->over) return;
    int m = 0;
    for (int i = 0; i < 4; i++) {
        uint16_t ln[4];
        for (int j = 0; j < 4; j++) ln[j] = (d==0)?a->g2[i][j]:(d==1)?a->g2[i][3-j]:(d==2)?a->g2[j][i]:a->g2[3-j][i];
        if (g2_slide(ln, &a->score)) m = 1;
        for (int j = 0; j < 4; j++) {
            if (d==0) a->g2[i][j]=ln[j]; else if (d==1) a->g2[i][3-j]=ln[j];
            else if (d==2) a->g2[j][i]=ln[j]; else a->g2[3-j][i]=ln[j];
        }
    }
    if (m) {
        if (a->score > a->best[0]) a->best[0] = a->score;
        g2_spawn(a);
        int ok = 0;
        for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) {
            uint16_t v = a->g2[r][c];
            if (!v || (r<3 && a->g2[r+1][c]==v) || (c<3 && a->g2[r][c+1]==v)) ok = 1;
        }
        if (!ok) a->over = 1;
    }
}
static uint16_t g2_col(uint16_t v) {
    switch (v) {
        case 0: return RGB565(205,193,180); case 2: return RGB565(238,228,218);
        case 4: return RGB565(237,224,200); case 8: return RGB565(242,177,121);
        case 16: return RGB565(245,149,99); case 32: return RGB565(246,124,95);
        case 64: return RGB565(246,94,59);  case 128: return RGB565(237,207,114);
        default: return RGB565(237,194,46);
    }
}
static void g2_draw(games_t *a) {
    static const uint16_t wt[] = { '2','0','4','8' };
    draw_bar_sk(a, wt, 4, RGB565(250,248,239), RGB565(143,122,102));
    draw_num(a, 4, STATUS_H+4, 60, 24, a->score, RGB565(255,255,255), 15);
    draw_num(a, 176, STATUS_H+4, 60, 24, a->best[0], RGB565(255,230,150), 15);
    fill(a, 6, 56, 228, 228, RGB565(187,173,160));
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) {
        int cx = 10 + c * 56, cy = 60 + r * 56;
        uint16_t v = a->g2[r][c];
        fill(a, cx, cy, 52, 52, g2_col(v));
        if (v) draw_num(a, cx, cy, 52, 52, v, v<=4?RGB565(119,110,101):RGB565(255,255,255), v<100?22:v<1000?18:14);
    }
}

/* ================= SNAKE (wrap-around walls) ================= */
static void sn_food(games_t *a) {
    for (int t = 0; t < 100; t++) {
        uint8_t fx = (uint8_t)(xorshift(a) % 16), fy = (uint8_t)(xorshift(a) % 16);
        int hit = 0;
        for (uint16_t i = 0; i < a->sn_len; i++) if (a->sn_x[i]==fx && a->sn_y[i]==fy) hit = 1;
        if (!hit) { a->sn_fx = fx; a->sn_fy = fy; return; }
    }
}
static void sn_init(games_t *a) {
    a->sn_len = 3; a->sn_dir = 0; a->score = 0; a->over = 0;
    for (int i = 0; i < 3; i++) { a->sn_x[i] = (uint8_t)(8 - i); a->sn_y[i] = 8; }
    sn_food(a);
}
static void sn_step(games_t *a, int ndir) {
    if (a->over) return;
    if (ndir >= 0 && ((ndir ^ 2) != a->sn_dir)) a->sn_dir = (uint8_t)ndir;
    int nx = (a->sn_x[0] + (a->sn_dir==0?1:a->sn_dir==2?-1:0) + 16) & 15;
    int ny = (a->sn_y[0] + (a->sn_dir==1?1:a->sn_dir==3?-1:0) + 16) & 15;
    for (uint16_t i = 0; i < a->sn_len - 1; i++) if (a->sn_x[i]==nx && a->sn_y[i]==ny) { a->over = 1; return; }
    int eat = (nx == a->sn_fx && ny == a->sn_fy);
    if (eat && a->sn_len < 250) a->sn_len++;
    for (int i = (int)a->sn_len - 1; i > 0; i--) { a->sn_x[i] = a->sn_x[i-1]; a->sn_y[i] = a->sn_y[i-1]; }
    a->sn_x[0] = (uint8_t)nx; a->sn_y[0] = (uint8_t)ny;
    if (eat) { a->score += 10; if (a->score > a->best[1]) a->best[1] = a->score; sn_food(a); }
}
static void sn_draw(games_t *a) {
    static const uint16_t wt[] = { 0x05E1,0x05E0,0x05D9,0x05D9,0x05E7 };
    draw_bar_sk(a, wt, 5, RGB565(20,30,20), RGB565(40,90,40));
    draw_num(a, 4, STATUS_H+4, 60, 24, a->score, RGB565(255,255,255), 15);
    draw_num(a, 176, STATUS_H+4, 60, 24, a->best[1], RGB565(255,230,150), 15);
    fill(a, 8, 56, 224, 224, RGB565(10,15,10));
    fill(a, 8 + a->sn_fx * 14 + 2, 56 + a->sn_fy * 14 + 2, 10, 10, RGB565(240,60,60));
    for (uint16_t i = 0; i < a->sn_len; i++) {
        fill(a, 8 + a->sn_x[i] * 14 + 1, 56 + a->sn_y[i] * 14 + 1, 12, 12, i==0?RGB565(140,255,140):RGB565(60,200,60));
    }
}

/* ================= TETRIS (Next piece + Hard Drop) ================= */
static uint16_t tt_mask(uint8_t t, uint8_t r) {
    static const uint16_t m[7][4] = {
        {0x0F00,0x2222,0x00F0,0x4444}, {0x0660,0x0660,0x0660,0x0660},
        {0x0E40,0x4C40,0x4E00,0x4640}, {0x06C0,0x4620,0x06C0,0x4620},
        {0x0C60,0x2640,0x0C60,0x2640}, {0x0E20,0x44C0,0x8E00,0x6440},
        {0x0E80,0xC440,0x2E00,0x4460}
    };
    return m[t % 7][r & 3];
}
static int tt_fit(games_t *a, int x, int y, uint8_t t, uint8_t r) {
    uint16_t m = tt_mask(t, r);
    for (int py = 0; py < 4; py++) for (int px = 0; px < 4; px++) {
        if (m & (0x8000 >> (py * 4 + px))) {
            int bx = x + px, by = y + py;
            if (bx < 0 || bx >= 10 || by >= 18) return 0;
            if (by >= 0 && a->tt_b[by][bx]) return 0;
        }
    }
    return 1;
}
static void tt_spawn(games_t *a) {
    a->tt_t = a->tt_next;
    a->tt_next = (uint8_t)(xorshift(a) % 7);
    a->tt_r = 0; a->tt_x = 3; a->tt_y = 0;
    if (!tt_fit(a, a->tt_x, a->tt_y, a->tt_t, a->tt_r)) a->over = 1;
}
static void tt_init(games_t *a) {
    g_memset(a->tt_b, 0, sizeof(a->tt_b)); a->score = 0; a->tt_lines = 0; a->over = 0;
    a->tt_next = (uint8_t)(xorshift(a) % 7);
    tt_spawn(a);
}
static void tt_lock(games_t *a) {
    uint16_t m = tt_mask(a->tt_t, a->tt_r);
    for (int py = 0; py < 4; py++) for (int px = 0; px < 4; px++) {
        if (m & (0x8000 >> (py * 4 + px))) {
            int bx = a->tt_x + px, by = a->tt_y + py;
            if (by >= 0 && by < 18 && bx >= 0 && bx < 10) a->tt_b[by][bx] = (uint8_t)(a->tt_t + 1);
        }
    }
    for (int r = 17; r >= 0; r--) {
        int full = 1;
        for (int c = 0; c < 10; c++) if (!a->tt_b[r][c]) full = 0;
        if (full) {
            a->score += 100; a->tt_lines++;
            if (a->score > a->best[2]) a->best[2] = a->score;
            for (int rr = r; rr > 0; rr--) for (int c = 0; c < 10; c++) a->tt_b[rr][c] = a->tt_b[rr-1][c];
            for (int c = 0; c < 10; c++) a->tt_b[0][c] = 0;
            r++;
        }
    }
    tt_spawn(a);
}
static void tt_draw(games_t *a) {
    static const uint16_t wt[] = { 0x05D8,0x05D8,0x05E8,0x05D9,0x05E1 };
    static const uint16_t cols[8] = {
        RGB565(20,20,30), RGB565(0,220,220), RGB565(220,220,0), RGB565(180,0,220),
        RGB565(0,220,0), RGB565(220,0,0), RGB565(0,80,220), RGB565(220,140,0)
    };
    draw_bar_sk(a, wt, 5, RGB565(15,15,25), RGB565(50,60,110));
    draw_num(a, 4, STATUS_H+4, 60, 24, a->score, RGB565(255,255,255), 15);
    draw_num(a, 176, STATUS_H+4, 60, 24, a->tt_lines, RGB565(255,230,150), 15);
    fill(a, 14, 56, 130, 234, RGB565(25,25,35));
    for (int r = 0; r < 18; r++) for (int c = 0; c < 10; c++) {
        uint8_t v = a->tt_b[r][c];
        if (v) fill(a, 14 + c * 13 + 1, 56 + r * 13 + 1, 11, 11, cols[v & 7]);
    }
    uint16_t m = tt_mask(a->tt_t, a->tt_r);
    for (int py = 0; py < 4; py++) for (int px = 0; px < 4; px++) {
        if (m & (0x8000 >> (py * 4 + px))) {
            int bx = a->tt_x + px, by = a->tt_y + py;
            if (by >= 0 && by < 18 && bx >= 0 && bx < 10)
                fill(a, 14 + bx * 13 + 1, 56 + by * 13 + 1, 11, 11, cols[(a->tt_t + 1) & 7]);
        }
    }
    /* Next piece box */
    fill(a, 158, 60, 68, 68, RGB565(30,30,45));
    uint16_t nm = tt_mask(a->tt_next, 0);
    for (int py = 0; py < 4; py++) for (int px = 0; px < 4; px++) {
        if (nm & (0x8000 >> (py * 4 + px)))
            fill(a, 166 + px * 13, 72 + py * 13, 11, 11, cols[(a->tt_next + 1) & 7]);
    }
}

/* ================= MINESWEEPER ================= */
static void mn_init(games_t *a) {
    g_memset(a->mn_v, 0, sizeof(a->mn_v));
    g_memset(a->mn_s, 0, sizeof(a->mn_s));
    a->mn_cx = 3; a->mn_cy = 3; a->over = 0; a->mn_win = 0; a->mn_flags = 0;
    int placed = 0;
    while (placed < 10) {
        int x = (int)(xorshift(a) % 8), y = (int)(xorshift(a) % 8);
        if (a->mn_v[y][x] != 9) { a->mn_v[y][x] = 9; placed++; }
    }
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) if (a->mn_v[y][x] != 9) {
        uint8_t cnt = 0;
        for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
            int nx = x + dx, ny = y + dy;
            if (nx >= 0 && nx < 8 && ny >= 0 && ny < 8 && a->mn_v[ny][nx] == 9) cnt++;
        }
        a->mn_v[y][x] = cnt;
    }
}
static void mn_open(games_t *a, int x, int y) {
    if (x < 0 || x >= 8 || y < 0 || y >= 8 || a->mn_s[y][x] != 0) return;
    a->mn_s[y][x] = 1;
    if (a->mn_v[y][x] == 9) { a->over = 1; return; }
    if (a->mn_v[y][x] == 0) {
        for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) if (dx || dy) mn_open(a, x + dx, y + dy);
    }
    int left = 0;
    for (int yy = 0; yy < 8; yy++) for (int xx = 0; xx < 8; xx++) if (a->mn_s[yy][xx] != 1 && a->mn_v[yy][xx] != 9) left++;
    if (left == 0) { a->over = 1; a->mn_win = 1; }
}
static void mn_draw(games_t *a) {
    static const uint16_t wt[] = { 0x05DE,0x05D5,0x05E7,0x05E9,0x05D9,0x05DD };
    draw_bar_sk(a, wt, 6, RGB565(220,220,220), RGB565(70,90,110));
    draw_num(a, 176, STATUS_H+4, 60, 24, a->mn_flags <= 10 ? (uint32_t)(10 - a->mn_flags) : 0, RGB565(255,230,150), 15);
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
        int cx = 12 + x * 27, cy = 62 + y * 27;
        uint16_t bg = (a->mn_s[y][x] == 1) ? RGB565(240,240,240) : RGB565(160,160,170);
        if (x == a->mn_cx && y == a->mn_cy) bg = RGB565(255,230,120);
        fill(a, cx, cy, 25, 25, bg);
        if (a->mn_s[y][x] == 2) {
            fill(a, cx + 8, cy + 8, 9, 9, RGB565(220,40,40));
        } else if (a->mn_s[y][x] == 1 || (a->over && a->mn_v[y][x] == 9)) {
            if (a->mn_v[y][x] == 9) fill(a, cx + 6, cy + 6, 13, 13, RGB565(20,20,20));
            else if (a->mn_v[y][x] > 0) draw_num(a, cx, cy, 25, 25, a->mn_v[y][x], RGB565(20,60,180), 15);
        }
    }
}

/* ================= HUB & RENDER ================= */
static void render(games_t *a) {
    if (!a->win || !FN_MMK_IsFocusWin(a->win)) return;
    if (!get_fb(a)) return;
    if (a->mode == GM_MENU) {
        static const uint16_t wt[] = { 0x05DE,0x05E9,0x05D7,0x05E7,0x05D9,0x05DD };
        static const uint16_t m0[] = { '2','0','4','8',' ','-',' ',0x05DE,0x05D9,0x05D6,0x05D5,0x05D2 };
        static const uint16_t m1[] = { 0x05E1,0x05E0,0x05D9,0x05D9,0x05E7,' ','-',' ',0x05E0,0x05D7,0x05E9 };
        static const uint16_t m2[] = { 0x05D8,0x05D8,0x05E8,0x05D9,0x05E1,' ','-',' ',0x05E7,0x05D5,0x05D1,0x05D9,0x05D5,0x05EA };
        static const uint16_t m3[] = { 0x05DE,0x05D5,0x05E7,0x05E9,0x05D9,0x05DD,' ','-',' ',0x05D7,0x05E9,0x05D9,0x05D1,0x05D4 };
        const uint16_t *items[4] = { m0, m1, m2, m3 };
        const uint16_t lens[4]   = { 12, 11, 14, 14 };

        fill(a, 0, STATUS_H, LCD_W, LCD_H - STATUS_H, RGB565(242,240,235));
        fill(a, 0, STATUS_H, LCD_W, 34, RGB565(45,85,140));
        draw_wstr(8, STATUS_H, LCD_W - 16, 34, wt, 6, RGB565(255,255,255), 18, ALIGN_CENTER_VMID);
        for (int i = 0; i < 4; i++) {
            int y = 64 + i * 50;
            uint16_t bg = (i == a->menu_sel) ? RGB565(45,85,140) : RGB565(225,222,215);
            uint16_t fg = (i == a->menu_sel) ? RGB565(255,255,255) : RGB565(30,30,30);
            fill(a, 14, y, 212, 42, bg);
            draw_wstr(20, y, 200, 42, items[i], lens[i], fg, 16, ALIGN_CENTER_VMID);
        }
        fill(a, 0, 296, LCD_W, 24, RGB565(45,85,140));
        static const uint16_t w_play[] = { 0x05E9,0x05D7,0x05E7 };
        static const uint16_t w_exit[] = { 0x05D9,0x05E6,0x05D9,0x05D0,0x05D4 };
        draw_wstr(6, 296, 70, 24, w_play, 3, RGB565(255,255,255), 15, ALIGN_LEFT_VMID);
        draw_wstr(164, 296, 70, 24, w_exit, 5, RGB565(255,255,255), 15, ALIGN_RIGHT_VMID);
    } else if (a->mode == GM_2048) g2_draw(a);
    else if (a->mode == GM_SNAKE)  sn_draw(a);
    else if (a->mode == GM_TETRIS) tt_draw(a);
    else if (a->mode == GM_MINES)  mn_draw(a);

    if (a->mode != GM_MENU && a->over) {
        static const uint16_t w_over[] = { 'G','a','m','e',' ','O','v','e','r' };
        static const uint16_t w_win[]  = { 'Y','o','u',' ','W','i','n','!' };
        fill(a, 30, 150, 180, 44, RGB565(40,40,40));
        draw_wstr(30, 150, 180, 44, (a->mode==GM_MINES && a->mn_win)?w_win:w_over,
                  (a->mode==GM_MINES && a->mn_win)?8:9, RGB565(255,255,255), 20, ALIGN_CENTER_VMID);
    }

    GUI_RECT_T inv = { 0, STATUS_H, LCD_W - 1, LCD_H - 1 };
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, inv);
}

static void start_mode(games_t *a, uint8_t m) {
    a->mode = m;
    if (m == GM_2048) g2_init(a);
    else if (m == GM_SNAKE) sn_init(a);
    else if (m == GM_TETRIS) tt_init(a);
    else if (m == GM_MINES) mn_init(a);
}

static uint32_t win_proc(uint32_t win, uint32_t msg, uint32_t param) {
    (void)param;
    games_t *a = (games_t *)FN_MMK_GetWinAddData(win);
    if (!a || a->magic != APP_MAGIC) return 0;

    if (msg == MSG_OPEN_WINDOW) {
        a->win = win; a->rng = win ^ 0xA5A55A5Au; a->mode = GM_MENU;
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
        a->magic = 0; g_free(a);
        return 1;
    }
    if ((msg & 0xFB00u) == 0xFA00u) {
        uint8_t k = (uint8_t)(msg & 0xFFu);
        if (k == KEY_RED) return 0;
        if (a->mode == GM_MENU) {
            if (k == KEY_UP || k == KEY_2) a->menu_sel = (uint8_t)((a->menu_sel + 3) % 4);
            else if (k == KEY_DOWN || k == KEY_8) a->menu_sel = (uint8_t)((a->menu_sel + 1) % 4);
            else if (k == KEY_OK || k == KEY_5 || k == KEY_LSK) start_mode(a, (uint8_t)(a->menu_sel + 1));
            else if (k == KEY_RSK) { FN_MMK_CloseWin(win); return 1; }
        } else {
            if (k == KEY_RSK) a->mode = GM_MENU;
            else if (k == KEY_LSK || k == KEY_0) start_mode(a, a->mode);
            else if (a->over && (k == KEY_OK || k == KEY_5)) start_mode(a, a->mode);
            else if (a->mode == GM_2048) {
                if (k == KEY_LEFT || k == KEY_4) g2_move(a, 0);
                else if (k == KEY_RIGHT || k == KEY_6) g2_move(a, 1);
                else if (k == KEY_UP || k == KEY_2) g2_move(a, 2);
                else if (k == KEY_DOWN || k == KEY_8) g2_move(a, 3);
            } else if (a->mode == GM_SNAKE) {
                if (k == KEY_RIGHT || k == KEY_6) sn_step(a, 0);
                else if (k == KEY_DOWN || k == KEY_8) sn_step(a, 1);
                else if (k == KEY_LEFT || k == KEY_4) sn_step(a, 2);
                else if (k == KEY_UP || k == KEY_2) sn_step(a, 3);
                else if (k == KEY_OK || k == KEY_5) sn_step(a, -1);
            } else if (a->mode == GM_TETRIS && !a->over) {
                if ((k == KEY_LEFT || k == KEY_4) && tt_fit(a, a->tt_x - 1, a->tt_y, a->tt_t, a->tt_r)) a->tt_x--;
                else if ((k == KEY_RIGHT || k == KEY_6) && tt_fit(a, a->tt_x + 1, a->tt_y, a->tt_t, a->tt_r)) a->tt_x++;
                else if ((k == KEY_UP || k == KEY_2) && tt_fit(a, a->tt_x, a->tt_y, a->tt_t, (uint8_t)((a->tt_r + 1) & 3))) a->tt_r = (uint8_t)((a->tt_r + 1) & 3);
                else if (k == KEY_DOWN || k == KEY_8) {
                    if (tt_fit(a, a->tt_x, a->tt_y + 1, a->tt_t, a->tt_r)) a->tt_y++;
                    else tt_lock(a);
                } else if (k == KEY_OK || k == KEY_5) {
                    while (tt_fit(a, a->tt_x, a->tt_y + 1, a->tt_t, a->tt_r)) a->tt_y++;
                    tt_lock(a);
                }
            } else if (a->mode == GM_MINES && !a->over) {
                if (k == KEY_LEFT || k == KEY_4) { if (a->mn_cx > 0) a->mn_cx--; }
                else if (k == KEY_RIGHT || k == KEY_6) { if (a->mn_cx < 7) a->mn_cx++; }
                else if (k == KEY_UP || k == KEY_2) { if (a->mn_cy > 0) a->mn_cy--; }
                else if (k == KEY_DOWN || k == KEY_8) { if (a->mn_cy < 7) a->mn_cy++; }
                else if (k == KEY_OK || k == KEY_5) mn_open(a, a->mn_cx, a->mn_cy);
                else if (k == KEY_HASH || k == KEY_STAR) {
                    if (a->mn_s[a->mn_cy][a->mn_cx] == 0) { a->mn_s[a->mn_cy][a->mn_cx] = 2; a->mn_flags++; }
                    else if (a->mn_s[a->mn_cy][a->mn_cx] == 2) { a->mn_s[a->mn_cy][a->mn_cx] = 0; if (a->mn_flags) a->mn_flags--; }
                }
            }
        }
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
        return 1;
    }
    return 0;
}

void GamesHub_Open(void) {
    games_t *a = (games_t *)g_alloc(sizeof(games_t));
    if (!a) return;
    g_memset(a, 0, sizeof(*a));
    a->magic = APP_MAGIC;
    static const MMI_WIN_TAB_ITEM_T tab[3] = {
        { 0x0000F001u, (uint32_t)win_proc },
        { 0x0000F002u, WIN_ID_GAMES },
        { 0x0000F030u, 0 }
    };
    if (!FN_MMK_CreateWin(tab, a)) { a->magic = 0; g_free(a); }
}

void GamesLabel_Fill(MMI_STRING_T *out) {
    static const uint16_t w_name[] = { 0x05DE,0x05E9,0x05D7,0x05E7,0x05D9,0x05DD, 0 };
    if (out) { out->wstr_ptr = (uint16_t *)w_name; out->wstr_len = 6; out->is_ucs2 = 0; }
}
