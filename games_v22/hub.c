/* Games collection v22 - hub: categories, game list, window, timer, records. */
#define ASSET_ICONS
#include "games.h"

static const game_t *const k_games[N_GAMES] = {
    &game_snake, &game_blocks, &game_breakout, &game_shooter,
    &game_2048, &game_soko, &game_mines, &game_sudoku, &game_fifteen, &game_flip, &game_same,
    &game_chess, &game_c4, &game_reversi, &game_checkers,
};
static const char *const k_cat_name[CAT_COUNT] = { "פעולה", "חשיבה ופאזלים", "לוח" };
static const uint8_t k_cat_icon[CAT_COUNT] = { IC_SHOOTER, IC_SOKO, IC_CHESS };

#define C_BG    RGB(242,240,235)
#define C_BAR   RGB(45,85,140)
#define C_ROW   RGB(225,222,215)
#define C_TXT   RGB(30,30,30)

/* ---------------- basic services ---------------- */
void g_zero(void *p, uint32_t n) { volatile uint8_t *d = (volatile uint8_t *)p; while (n--) *d++ = 0; }

uint32_t g_rnd(app_t *a, uint32_t n) {
    uint32_t x = a->rng ? a->rng : 0x2545F491u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    a->rng = x;
    return n ? x % n : x;
}

int g_dir(int k) {
    if (k == KEY_UP || k == KEY_2) return D_UP;
    if (k == KEY_RIGHT || k == KEY_6) return D_RIGHT;
    if (k == KEY_DOWN || k == KEY_8) return D_DOWN;
    if (k == KEY_LEFT || k == KEY_4) return D_LEFT;
    return D_NONE;
}
int g_is_ok(int k) { return k == KEY_OK || k == KEY_5; }

static int get_fb(app_t *a) {
    uint32_t s = 0, w = 0, h = 0; void *fb = 0;
    if (!FN_GUILCD_GetLayerInfo(LCD_DEV_MAIN, &s, &w, &h, &fb) || !fb || w < LCD_W || h < LCD_H || s < w) return 0;
    uint32_t fmt = FN_GUILCD_GetPixelFormat(LCD_DEV_MAIN);
    a->fb = fb; a->stride = s; a->bpp32 = (fmt == 0 || fmt == 9);
    return 1;
}

void g_fill(app_t *a, int x, int y, int w, int h, uint16_t c) {
    if (!a->fb) return;
    if (x < 0) { w += x; x = 0; }
    if (y < STATUS_H) { h -= STATUS_H - y; y = STATUS_H; }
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

void g_icon(app_t *a, const uint16_t *bm, int x, int y, int sc, uint16_t col) {
    for (int r = 0; r < 12; r++) {
        uint16_t v = bm[r];
        for (int c = 0; c < 12; c++)
            if (v & (0x800 >> c)) g_fill(a, x + c * sc, y + r * sc, sc, sc, col);
    }
}

static void draw_w(int x, int y, int w, int h, const uint16_t *ws, uint32_t len, uint16_t col, uint32_t font, uint32_t align) {
    if (!len || w <= 0) return;
    if (y < STATUS_H) { h -= STATUS_H - y; y = STATUS_H; }
    if (h <= 0) return;
    GUI_RECT_T r = { (int16_t)x, (int16_t)y, (int16_t)(x + w - 1), (int16_t)(y + h - 1) };
    MMI_STRING_T ms = { (uint16_t *)ws, (uint16_t)len, 0 };
    GUISTR_STYLE_T st;
    g_zero(&st, sizeof(st));
    FN_GUISTR_STYLE_Init(&st, align, font, col);
    FN_GUISTR_DrawTextInRect(LCD_DEV_MAIN, &r, &r, &ms, &st, 0x01u | GUISTR_STATE_WORDBREAK, -1);
}

/* UTF-8 (1..3 byte sequences) -> UTF-16 into a->wbuf */
static uint32_t u8_to_w(app_t *a, const char *s) {
    const uint8_t *p = (const uint8_t *)s; uint32_t n = 0;
    while (*p && n < 95) {
        uint32_t c = *p++;
        if (c >= 0xE0 && p[0] && p[1]) { c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2; }
        else if (c >= 0xC0 && p[0]) { c = ((c & 0x1F) << 6) | (p[0] & 0x3F); p += 1; }
        a->wbuf[n++] = (uint16_t)c;
    }
    return n;
}
void g_text(app_t *a, int x, int y, int w, int h, const char *u8, uint16_t col, uint32_t font, uint32_t align) {
    draw_w(x, y, w, h, a->wbuf, u8_to_w(a, u8), col, font, align);
}
void g_num(app_t *a, int x, int y, int w, int h, uint32_t v, uint16_t col, uint32_t font, uint32_t align) {
    uint16_t t[11]; int n = 0;
    (void)a;
    do { t[10 - n] = (uint16_t)('0' + v % 10); v /= 10; n++; } while (v && n < 10);
    draw_w(x, y, w, h, t + 11 - n, (uint32_t)n, col, font, align);
}

/* ---------------- records (D:\Games\scores_a/_b.dat, newest valid wins) ---------------- */
static uint32_t crc_fnv(const uint8_t *p, uint32_t n) {
    uint32_t h = 2166136261u;
    while (n--) { h ^= *p++; h *= 16777619u; }
    return h;
}
static void save_path(app_t *a, char drive, int slot) {
    static const char base[] = "?:\\Games\\scores_a.dat";
    uint32_t i = 0;
    for (; base[i]; i++) a->wpath[i] = (uint8_t)base[i];
    a->wpath[0] = (uint8_t)drive;
    if (slot < 0) a->wpath[8] = 0;               /* directory only */
    else { a->wpath[i] = 0; a->wpath[16] = (uint16_t)('a' + slot); }
}
static void load_records(app_t *a) {
    save_t tmp; uint32_t best_seq = 0; int found = 0;
    for (int d = 0; d < 2; d++) for (int s = 0; s < 2; s++) {
        save_path(a, d ? 'E' : 'D', s);
        SFS_HANDLE h = FN_SFS_CreateFile(a->wpath, SFS_MODE_READ_EXIST, 0, 0);
        if (!h) continue;
        uint32_t rd = 0;
        uint32_t rc = FN_SFS_ReadFile(h, &tmp, sizeof(tmp), &rd, 0);
        FN_SFS_CloseFile(h);
        if (rc || rd != sizeof(tmp) || tmp.magic != SAVE_MAGIC) continue;
        if (tmp.crc != crc_fnv((const uint8_t *)&tmp, sizeof(tmp) - 4)) continue;
        if (!found || tmp.seq > best_seq) {
            const uint8_t *src = (const uint8_t *)&tmp; uint8_t *dst = (uint8_t *)&a->sv;
            for (uint32_t i = 0; i < sizeof(tmp); i++) dst[i] = src[i];
            best_seq = tmp.seq; found = 1;
        }
    }
    if (!found) { g_zero(&a->sv, sizeof(a->sv)); a->sv.magic = SAVE_MAGIC; }
    if (a->sv.soko_level >= SOKO_LEVELS) a->sv.soko_level = 0;
}
void g_save(app_t *a) {
    a->sv.magic = SAVE_MAGIC;
    a->sv.seq++;
    a->sv.crc = crc_fnv((const uint8_t *)&a->sv, sizeof(a->sv) - 4);
    for (int d = 0; d < 2; d++) {
        save_path(a, d ? 'E' : 'D', -1);
        FN_SFS_CreateDirectory(a->wpath, 0);       /* fails harmlessly if it exists */
        save_path(a, d ? 'E' : 'D', (int)(a->sv.seq & 1));
        SFS_HANDLE h = FN_SFS_CreateFile(a->wpath, SFS_MODE_WRITE_CREATE, 0, 0);
        if (!h) continue;
        uint32_t wr = 0;
        uint32_t rc = FN_SFS_WriteFile(h, &a->sv, sizeof(a->sv), &wr, 0);
        FN_SFS_CloseFile(h);
        if (!rc && wr == sizeof(a->sv)) return;
    }
}

void g_set_best(app_t *a, uint32_t v) {
    if (v > a->sv.best[a->game]) { a->sv.best[a->game] = v; g_save(a); }
}

static void timer_stop(app_t *a) {
    if (a->timer) { FN_MMK_StopTimer(a->timer); a->timer = 0; }
}
static void timer_start(app_t *a) {
    const game_t *g = k_games[a->game];
    timer_stop(a);
    if (a->screen != SC_PLAY || a->over || a->paused || !a->win) return;
    if (a->kick) a->timer = FN_MMK_CreateWinTimer(a->win, (uint32_t)a->kick * 10u, 0, 0, 0); /* one-shot */
    else if (g->tick) a->timer = FN_MMK_CreateWinTimer(a->win, (uint32_t)g->tick * 10u, 1, 0, 0);
}
void g_kick_ms(app_t *a, uint32_t ms) {
    uint32_t t = ms / 10u;
    a->kick = (uint8_t)(t ? (t > 255u ? 255u : t) : 1u);
    timer_start(a);
}
void g_kick(app_t *a) { g_kick_ms(a, 30); }

void g_finish(app_t *a, int won) {
    const game_t *g = k_games[a->game];
    uint32_t *b = &a->sv.best[a->game];
    a->over = won ? 2 : 1;
    timer_stop(a);
    if (g->flags & GF_WINS) { if (won) { (*b)++; g_save(a); } }
    else if (g->flags & GF_LOWER) { if (won && (!*b || a->score < *b)) { *b = a->score; g_save(a); } }
    else if (a->score > *b) { *b = a->score; g_save(a); }
}

static void start_game(app_t *a, uint8_t gi) {
    a->game = gi; a->screen = SC_PLAY;
    a->over = 0; a->paused = 0; a->score = 0; a->moves = 0; a->kick = 0;
    g_zero(&a->u, sizeof(a->u));
    k_games[gi]->init(a);
    timer_start(a);
}

/* ---------------- rendering ---------------- */
/* ok = 1: the square centre key (OK) does what the left soft key does -> shown in the middle */
static void softkeys(app_t *a, const char *l, const char *r, uint16_t bar, int ok) {
    g_fill(a, 0, BOT, LCD_W, LCD_H - BOT, bar);
    g_text(a, 4, BOT, ok ? 78 : 110, LCD_H - BOT, l, C_WHITE, 16, ALIGN_LEFT_VMID);
    if (ok) {
        g_fill(a, 86, BOT + 7, 10, 10, C_WHITE);
        g_fill(a, 88, BOT + 9, 6, 6, bar);
        g_text(a, 98, BOT, 60, LCD_H - BOT, "אישור", C_WHITE, 14, ALIGN_CENTER_VMID);
    }
    g_text(a, ok ? 158 : 126, BOT, ok ? 78 : 110, LCD_H - BOT, r, C_WHITE, 16, ALIGN_RIGHT_VMID);
}

static uint32_t cat_games(uint8_t cat, uint8_t *idx) {
    uint32_t n = 0;
    for (uint8_t i = 0; i < N_GAMES; i++) if (k_games[i]->cat == cat) { if (idx) idx[n] = i; n++; }
    return n;
}

static void render_home(app_t *a) {
    g_fill(a, 0, STATUS_H, LCD_W, BOT - STATUS_H, C_BG);
    g_fill(a, 0, HDR_Y, LCD_W, 32, C_BAR);
    g_text(a, 0, HDR_Y, LCD_W, 32, "משחקים", C_WHITE, 20, ALIGN_CENTER_VMID);
    for (int c = 0; c < CAT_COUNT; c++) {
        int y = 62 + c * 76, on = (c == a->cat);
        g_fill(a, 10, y, 220, 66, on ? C_BAR : C_ROW);
        g_icon(a, g_icons[k_cat_icon[c]], 178, y + 9, 4, on ? C_WHITE : C_BAR);
        g_text(a, 14, y + 4, 156, 34, k_cat_name[c], on ? C_WHITE : C_TXT, 18, ALIGN_RIGHT_VMID);
        g_num(a, 14, y + 36, 40, 26, cat_games((uint8_t)c, 0), on ? C_WHITE : C_TXT, 14, ALIGN_LEFT_VMID);
        g_text(a, 40, y + 36, 130, 26, "משחקים", on ? C_WHITE : C_TXT, 14, ALIGN_RIGHT_VMID);
    }
    g_text(a, 6, 278, 228, 18, "אישור / שמאלי - בחירה   # - שיאים", C_TXT, 12, ALIGN_CENTER_VMID);
    softkeys(a, "בחר", "יציאה", C_BAR, 1);
}

static void render_list(app_t *a) {
    uint8_t idx[N_GAMES]; uint32_t n = cat_games(a->cat, idx);
    g_fill(a, 0, STATUS_H, LCD_W, BOT - STATUS_H, C_BG);
    g_fill(a, 0, HDR_Y, LCD_W, 32, C_BAR);
    g_text(a, 0, HDR_Y, LCD_W, 32, k_cat_name[a->cat], C_WHITE, 18, ALIGN_CENTER_VMID);
    g_text(a, 4, HDR_Y, 60, 32, "#:שיאים", C_WHITE, 12, ALIGN_LEFT_VMID);
    for (uint32_t i = 0; i < n; i++) {
        const game_t *g = k_games[idx[i]];
        int y = 54 + (int)i * 31, on = (i == a->sel);
        g_fill(a, 4, y, 232, 29, on ? C_BAR : C_ROW);
        g_fill(a, 205, y + 2, 26, 25, g->bar);
        g_icon(a, g_icons[g->icon], 206, y + 2, 2, C_WHITE);
        g_text(a, 60, y, 140, 29, g->name, on ? C_WHITE : C_TXT, 16, ALIGN_RIGHT_VMID);
        uint32_t b = a->sv.best[idx[i]];
        if (b) g_num(a, 8, y, 52, 29, b, on ? RGB(255,230,150) : RGB(120,90,20), 14, ALIGN_LEFT_VMID);
    }
    if (a->sel < n) g_text(a, 6, 268, 228, 28, k_games[idx[a->sel]]->help, C_TXT, 12, ALIGN_RIGHT_VMID);
    softkeys(a, "שחק", "חזור", C_BAR, 1);
}

static void render_scores(app_t *a) {
    uint8_t idx[N_GAMES]; uint32_t n = cat_games(a->cat, idx);
    g_fill(a, 0, STATUS_H, LCD_W, BOT - STATUS_H, C_BG);
    g_fill(a, 0, HDR_Y, LCD_W, 32, C_BAR);
    g_text(a, 10, HDR_Y, 76, 32, "שיאים:", C_WHITE, 16, ALIGN_LEFT_VMID);
    g_text(a, 88, HDR_Y, 142, 32, k_cat_name[a->cat], RGB(255,230,150), 16, ALIGN_RIGHT_VMID);
    uint32_t total = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t gi = idx[i];
        const game_t *g = k_games[gi];
        int y = 56 + (int)i * 31;
        g_fill(a, 6, y, 228, 28, C_ROW);
        g_fill(a, 204, y + 2, 26, 24, g->bar);
        g_icon(a, g_icons[g->icon], 205, y + 2, 2, C_WHITE);
        g_text(a, 96, y, 104, 28, g->name, C_TXT, 15, ALIGN_RIGHT_VMID);
        uint32_t b = a->sv.best[gi];
        total += b;
        if (b) {
            const char *u = (g->flags & GF_WINS) ? "נצ'" : (g->flags & GF_LOWER) ? "מהל'" : "נק'";
            g_num(a, 10, y, 52, 28, b, RGB(30,90,40), 15, ALIGN_LEFT_VMID);
            g_text(a, 58, y, 36, 28, u, RGB(90,90,90), 13, ALIGN_LEFT_VMID);
        } else {
            g_text(a, 10, y, 80, 28, "---", RGB(130,130,130), 14, ALIGN_LEFT_VMID);
        }
    }
    g_text(a, 120, 272, 112, 22, "סה\"כ בקטגוריה:", C_TXT, 13, ALIGN_RIGHT_VMID);
    g_num(a, 10, 272, 100, 22, total, C_BAR, 15, ALIGN_LEFT_VMID);
    softkeys(a, "< קטגוריה >", "חזור", C_BAR, 0);
}

static void render_snake_set(app_t *a) {
    static const char *const labels[4] = { "מהירות ריצה", "קירות מסך", "גדילה וניקוד", "התחל משחק" };
    static const char *const spds[4] = { "רגיל", "איטי", "מהיר", "טורבו" };
    g_fill(a, 0, STATUS_H, LCD_W, BOT - STATUS_H, RGB(20,30,20));
    g_fill(a, 0, HDR_Y, LCD_W, 32, RGB(40,110,40));
    g_text(a, 0, HDR_Y, LCD_W, 32, "הגדרות נחש", C_WHITE, 18, ALIGN_CENTER_VMID);
    for (int i = 0; i < 4; i++) {
        int y = 68 + i * 44, on = (i == a->sel);
        g_fill(a, 10, y, 220, 38, on ? RGB(40,110,40) : RGB(32,48,32));
        g_text(a, 114, y, 108, 38, labels[i], C_WHITE, 15, ALIGN_RIGHT_VMID);
        const char *val = "";
        if (i == 0) val = spds[a->sv.sn_speed & 3];
        else if (i == 1) val = a->sv.sn_walls ? "חוסמים" : "פתוחים";
        else if (i == 2) val = a->sv.sn_grow ? "כפול (+2)" : "רגיל (+1)";
        if (val[0]) g_text(a, 16, y, 96, 38, val, RGB(255,230,150), 15, ALIGN_LEFT_VMID);
    }
    g_text(a, 10, 252, 220, 28, "ימינה/שמאלה לשינוי  |  אישור להפעלה", RGB(180,220,180), 13, ALIGN_CENTER_VMID);
    softkeys(a, "שנה", "חזור", RGB(40,110,40), 1);
}

static void render_play(app_t *a) {
    const game_t *g = k_games[a->game];
    g_fill(a, 0, STATUS_H, LCD_W, BOT - STATUS_H, g->bg);
    g_fill(a, 0, HDR_Y, LCD_W, 32, g->bar);
    g_text(a, 60, HDR_Y, 120, 32, g->name, C_WHITE, 16, ALIGN_CENTER_VMID);
    g_num(a, 6, HDR_Y, 56, 32, a->score, C_WHITE, 16, ALIGN_LEFT_VMID);
    uint32_t b = a->sv.best[a->game];
    g_text(a, 202, HDR_Y, 34, 32, "שיא", RGB(255,230,150), 13, ALIGN_RIGHT_VMID);
    g_num(a, 166, HDR_Y, 34, 32, b, RGB(255,230,150), 13, ALIGN_LEFT_VMID);
    g->draw(a);
    if (a->over || a->paused) {
        g_fill(a, 24, 136, 192, 64, RGB(30,30,30));
        g_fill(a, 26, 138, 188, 60, a->over == 2 ? RGB(30,110,50) : RGB(60,60,60));
        g_text(a, 26, 138, 188, 32, a->paused ? "מושהה" : a->over == 2 ? "כל הכבוד!" : "המשחק נגמר", C_WHITE, 20, ALIGN_CENTER_VMID);
        g_text(a, 26, 168, 188, 28, a->paused ? "לחץ על מקש להמשך" : "אישור - שוב   ימני - רשימה", C_WHITE, 12, ALIGN_CENTER_VMID);
    }
    softkeys(a, "חדש", "חזור", g->bar, 0);
}

static void render(app_t *a) {
    if (!a->win || !FN_MMK_IsFocusWin(a->win) || !get_fb(a)) return;
    if (a->screen == SC_HOME) render_home(a);
    else if (a->screen == SC_LIST) render_list(a);
    else if (a->screen == SC_SCORES) render_scores(a);
    else if (a->screen == SC_SNAKE_SET) render_snake_set(a);
    else render_play(a);
    GUI_RECT_T inv = { 0, STATUS_H, LCD_W - 1, LCD_H - 1 };
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, inv);
}

/* ---------------- input ---------------- */
static void on_key(app_t *a, uint8_t k) {
    if (a->screen == SC_HOME) {
        if (k == KEY_UP || k == KEY_2) a->cat = (uint8_t)((a->cat + CAT_COUNT - 1) % CAT_COUNT);
        else if (k == KEY_DOWN || k == KEY_8) a->cat = (uint8_t)((a->cat + 1) % CAT_COUNT);
        else if (k == KEY_HASH) a->screen = SC_SCORES;
        else if (k >= KEY_1 && k < KEY_1 + CAT_COUNT) { a->cat = (uint8_t)(k - KEY_1); a->screen = SC_LIST; a->sel = 0; }
        else if (g_is_ok(k) || k == KEY_LSK) { a->screen = SC_LIST; a->sel = 0; }
        return;
    }
    if (a->screen == SC_LIST) {
        uint8_t idx[N_GAMES]; uint32_t n = cat_games(a->cat, idx);
        if (k == KEY_UP || k == KEY_2) a->sel = (uint8_t)((a->sel + n - 1) % n);
        else if (k == KEY_DOWN || k == KEY_8) a->sel = (uint8_t)((a->sel + 1) % n);
        else if (k == KEY_HASH) a->screen = SC_SCORES;
        else if (k == KEY_0 && a->sel < n && idx[a->sel] == 0) { a->screen = SC_SNAKE_SET; a->sel = 0; }
        else if (k >= KEY_1 && k <= KEY_9 && (uint32_t)(k - KEY_1) < n) start_game(a, idx[k - KEY_1]);
        else if (g_is_ok(k) || k == KEY_LSK) { if (a->sel < n) start_game(a, idx[a->sel]); }
        else if (k == KEY_RSK) a->screen = SC_HOME;
        return;
    }
    if (a->screen == SC_SCORES) {
        if (k == KEY_LEFT || k == KEY_4) a->cat = (uint8_t)((a->cat + CAT_COUNT - 1) % CAT_COUNT);
        else if (k == KEY_RIGHT || k == KEY_6 || k == KEY_LSK) a->cat = (uint8_t)((a->cat + 1) % CAT_COUNT);
        else if (k == KEY_RSK || g_is_ok(k)) a->screen = SC_LIST;
        return;
    }
    if (a->screen == SC_SNAKE_SET) {
        if (k == KEY_UP || k == KEY_2) a->sel = (uint8_t)((a->sel + 3) % 4);
        else if (k == KEY_DOWN || k == KEY_8) a->sel = (uint8_t)((a->sel + 1) % 4);
        else if (k == KEY_RSK) { g_save(a); a->screen = SC_LIST; a->sel = 0; }
        else if (k == KEY_LEFT || k == KEY_4 || k == KEY_RIGHT || k == KEY_6 || g_is_ok(k) || k == KEY_LSK) {
            int dir = (k == KEY_LEFT || k == KEY_4) ? -1 : 1;
            if (a->sel == 0) a->sv.sn_speed = (uint8_t)((a->sv.sn_speed + 4 + dir) & 3);
            else if (a->sel == 1) a->sv.sn_walls ^= 1;
            else if (a->sel == 2) a->sv.sn_grow ^= 1;
            else { g_save(a); start_game(a, 0); return; }
            g_save(a);
        }
        return;
    }
    /* SC_PLAY */
    if (k == KEY_RSK) {
        timer_stop(a);
        if (!a->over && !(k_games[a->game]->flags & (GF_WINS | GF_LOWER)) && a->score > a->sv.best[a->game]) {
            a->sv.best[a->game] = a->score; g_save(a);
        }
        a->screen = SC_LIST; return;
    }
    if (k == KEY_LSK) {
        if (!a->over && !(k_games[a->game]->flags & (GF_WINS | GF_LOWER)) && a->score > a->sv.best[a->game]) {
            a->sv.best[a->game] = a->score; g_save(a);
        }
        start_game(a, a->game); return;
    }
    if (a->game == 0 && (k == KEY_0 || k == KEY_HASH)) { timer_stop(a); a->screen = SC_SNAKE_SET; a->sel = 0; return; }
    if (a->paused) { a->paused = 0; timer_start(a); return; }
    if (a->over) { if (g_is_ok(k)) start_game(a, a->game); return; }
    k_games[a->game]->key(a, k);
}

static uint32_t win_proc(uint32_t win, uint32_t msg, uint32_t param) {
    (void)param;
    app_t *a = (app_t *)FN_MMK_GetWinAddData(win);
    if (!a || a->magic != APP_MAGIC) return 0;
    switch (msg) {
    case MSG_OPEN_WINDOW:
        a->win = win;
        a->rng = win ^ 0xA5A55A5Au;
        FN_GUIWIN_SetStbState(win);
        FN_GUIWIN_SetSoftkeyDisplay(win, 2, 1);
        FN_GUIWIN_SetTitleDisplay(win, 1);
        load_records(a);
        return 1;
    case MSG_FULL_PAINT: render(a); return 1;
    case MSG_GET_FOCUS:
        FN_MMIDEFAULT_TurnOnBackLight();
        FN_MMIDEFAULT_AllowTurnOffBackLight(0);
        timer_start(a);
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, 0, 0);
        return 1;
    case MSG_LOSE_FOCUS:
        if (a->screen == SC_PLAY && k_games[a->game]->tick && !a->over) a->paused = 1;
        timer_stop(a);
        FN_MMIDEFAULT_AllowTurnOffBackLight(1);
        return 1;
    case MSG_CLOSE_WINDOW:
        timer_stop(a);
        if (a->screen == SC_PLAY && !a->over && !(k_games[a->game]->flags & (GF_WINS | GF_LOWER)) && a->score > a->sv.best[a->game]) {
            a->sv.best[a->game] = a->score; g_save(a);
        }
        FN_MMIDEFAULT_AllowTurnOffBackLight(1);
        a->magic = 0;
        FN_SCI_FREE(a, "games.c", 1);
        return 1;
    case MSG_TIMER:
        if (a->timer && a->screen == SC_PLAY && !a->over && !a->paused) {
            if (a->kick) { a->kick = 0; a->timer = 0; }   /* one-shot timers free themselves */
            a->rng += 0x9E3779B9u;               /* time-dependent entropy */
            k_games[a->game]->step(a);
            render(a);
        }
        return 1;
    }
    if ((msg & 0xFB00u) == 0xFA00u) {
        uint8_t k = (uint8_t)(msg & 0xFFu);
        if (k == KEY_WEB) k = KEY_OK;
        if (k == KEY_RED) return 0;
        if (a->screen == SC_HOME && k == KEY_RSK) { FN_MMK_CloseWin(win); return 1; }   /* a may be freed */
        a->rng ^= (uint32_t)k * 0x01000193u;
        on_key(a, k);
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, 0, 0);
        return 1;
    }
    return 0;
}

void GamesHub_Open(void) {
    app_t *a = (app_t *)FN_SCI_ALLOCA(sizeof(app_t), "games.c", 1);
    if (!a) return;
    g_zero(a, sizeof(*a));
    a->magic = APP_MAGIC;
    static const MMI_WIN_TAB_ITEM_T tab[3] = {
        { 0x0000F001u, (uint32_t)win_proc },
        { 0x0000F002u, WIN_ID_GAMES },
        { 0x0000F030u, 0 }
    };
    if (!FN_MMK_CreateWin(tab, a)) { a->magic = 0; FN_SCI_FREE(a, "games.c", 1); }
}

void GamesLabel_Fill(MMI_STRING_T *out) {
    static const uint16_t w_name[] = { 0x05DE,0x05E9,0x05D7,0x05E7,0x05D9,0x05DD, 0 };
    if (out) { out->wstr_ptr = (uint16_t *)w_name; out->wstr_len = 6; out->is_ucs2 = 0; }
}

static uint32_t ico_blend(uint32_t bg, uint32_t fg, uint32_t a) {
    uint32_t rb = (((fg & 0x00FF00FFu) * a + (bg & 0x00FF00FFu) * (255u - a)) >> 8) & 0x00FF00FFu;
    uint32_t g  = (((fg & 0x0000FF00u) * a + (bg & 0x0000FF00u) * (255u - a)) >> 8) & 0x0000FF00u;
    uint32_t aa = ((fg >> 24) * a + (bg >> 24) * (255u - a)) / 255u;
    return (aa << 24) | rb | g;
}

__attribute__((section(".text2")))
void MainMenu_LoadIconsHook(uint8_t *ctx) {
    ((void (*)(void *))(0x88FC14D9u))(ctx);
    for (int i = 0; i < 9; i++) {
        if (ctx[0x28 + i] != 5) continue;
        uint32_t *buf = (uint32_t *)FN_SCI_ALLOCA((48u * 48u + 2u) * 4u, "g_ico", 1);
        if (!buf) return;
        buf[0] = 48u;
        buf[1] = 48u;
        uint32_t *px = buf + 2;
        for (int y = 0; y < 48; y++) {
            uint32_t r = (uint32_t)(58 + (y * 52) / 47);
            uint32_t g = (uint32_t)(72 - (y * 40) / 47);
            uint32_t b = (uint32_t)(210 - (y * 42) / 47);
            uint32_t base = 0xFF000000u | (r << 16) | (g << 8) | b;
            for (int x = 0; x < 48; x++) {
                /* Rounded square 44x44 centered at (23.5, 23.5) with radius 10 */
                int dx = x < 12 ? 12 - x : (x > 35 ? x - 35 : 0);
                int dy = y < 12 ? 12 - y : (y > 35 ? y - 35 : 0);
                int d2 = dx * dx + dy * dy;
                if (x < 2 || x > 45 || y < 2 || y > 45 || d2 > 121) { *px++ = 0; continue; }
                uint32_t c = base;
                if (d2 > 100) c = ico_blend(0x00000000u, base, (uint32_t)((121 - d2) * 12));
                if (y <= 5 && d2 <= 90) c = ico_blend(c, 0xFFFFFFFFu, 48);
                /* Gamepad body: two grips + center bridge */
                int gx = x - 24, gy = y - 24;
                int l2 = (x - 14) * (x - 14) + (y - 25) * (y - 25);
                int r2 = (x - 33) * (x - 33) + (y - 25) * (y - 25);
                int in_body = (l2 <= 72) || (r2 <= 72) || (gx >= -10 && gx <= 10 && gy >= -6 && gy <= 5);
                if (in_body) {
                    c = 0xFFF8FAFCu;
                    if (y > 28) c = 0xFFE2E8F0u;
                    /* Left D-pad */
                    if (((x >= 13 && x <= 15 && y >= 21 && y <= 27) || (y >= 23 && y <= 25 && x >= 11 && x <= 17)))
                        c = 0xFF1E293Bu;
                    /* Right 4 colored ABXY buttons */
                    if ((x - 33) * (x - 33) + (y - 21) * (y - 21) <= 2) c = 0xFFFACC15u; /* yellow */
                    if ((x - 33) * (x - 33) + (y - 27) * (y - 27) <= 2) c = 0xFF22C55Eu; /* green */
                    if ((x - 30) * (x - 30) + (y - 24) * (y - 24) <= 2) c = 0xFF3B82F6u; /* blue */
                    if ((x - 36) * (x - 36) + (y - 24) * (y - 24) <= 2) c = 0xFFEF4444u; /* red */
                }
                *px++ = c;
            }
        }
        ((uint32_t *)ctx)[1 + i] = (uint32_t)buf;
        return;
    }
}
