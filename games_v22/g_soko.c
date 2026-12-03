/* Warehouse keeper (Sokoban rules). Levels: sokoworld pack A by Brett Chalupa, CC0. */
#define ASSET_SOKO
#include "games.h"

static void so_load(app_t *a, int lvl) {
    soko_t *s = &a->u.so; const char *p = g_soko; int x = 0, y = 0;
    for (int i = 0; i < lvl; i++) { while (*p) p++; p++; }
    g_zero(s, sizeof(*s));
    for (int r = 0; r < 16; r++) for (int c = 0; c < 20; c++) s->m[r][c] = ' ';
    for (; *p; p++) {
        if (*p == '\n') { y++; x = 0; continue; }
        if (y < 16 && x < 20) {
            char ch = *p;
            if (ch == '@' || ch == '+') { s->px = (uint8_t)x; s->py = (uint8_t)y; ch = ch == '+' ? '.' : ' '; }
            if (ch == '$') s->boxes_left++;
            s->m[y][x] = ch;
            if (x + 1 > s->w) s->w = (uint8_t)(x + 1);
        }
        x++;
    }
    s->h = (uint8_t)(y + 1);
    s->lvl = (uint8_t)lvl;
    a->score = (uint32_t)lvl + 1;
}
static void so_init(app_t *a) { so_load(a, a->sv.soko_level); }

/* d: 0 up 1 right 2 down 3 left; returns 1 if moved */
static int so_move(soko_t *s, int d, int record) {
    static const int8_t dx[4] = { 0, 1, 0, -1 }, dy[4] = { -1, 0, 1, 0 };
    int x1 = s->px + dx[d], y1 = s->py + dy[d], x2 = x1 + dx[d], y2 = y1 + dy[d], push = 0;
    if (x1 < 0 || y1 < 0 || x1 >= 20 || y1 >= 16) return 0;
    char c1 = s->m[y1][x1];
    if (c1 == '#') return 0;
    if (c1 == '$' || c1 == '*') {
        if (x2 < 0 || y2 < 0 || x2 >= 20 || y2 >= 16) return 0;
        char c2 = s->m[y2][x2];
        if (c2 != ' ' && c2 != '.') return 0;
        s->m[y2][x2] = c2 == '.' ? '*' : '$';
        s->m[y1][x1] = c1 == '*' ? '.' : ' ';
        s->boxes_left = (uint8_t)(s->boxes_left + (c1 == '*') - (c2 == '.'));
        push = 1;
    }
    s->px = (uint8_t)x1; s->py = (uint8_t)y1; s->moves++;
    if (record) {
        if (s->nundo == sizeof(s->undo)) { for (int i = 1; i < (int)sizeof(s->undo); i++) s->undo[i - 1] = s->undo[i]; s->nundo--; }
        s->undo[s->nundo++] = (uint8_t)(d | (push << 2));
    }
    return 1;
}
static void so_undo(soko_t *s) {
    static const int8_t dx[4] = { 0, 1, 0, -1 }, dy[4] = { -1, 0, 1, 0 };
    if (!s->nundo) return;
    uint8_t u = s->undo[--s->nundo]; int d = u & 3;
    int bx = s->px + dx[d], by = s->py + dy[d];
    s->px = (uint8_t)(s->px - dx[d]); s->py = (uint8_t)(s->py - dy[d]);
    if (u & 4) {                                    /* pull the box back */
        char cb = s->m[by][bx], ch = s->m[by - dy[d]][bx - dx[d]];
        s->m[by][bx] = cb == '*' ? '.' : ' ';
        s->m[by - dy[d]][bx - dx[d]] = ch == '.' ? '*' : '$';
        s->boxes_left = (uint8_t)(s->boxes_left + (cb == '*') - (ch == '.'));
    }
    if (s->moves) s->moves--;
}
static void so_key(app_t *a, int k) {
    soko_t *s = &a->u.so; int d = g_dir(k);
    if (d != D_NONE) {
        if (so_move(s, d, 1) && !s->boxes_left) {
            uint8_t old = a->sv.soko_level; uint32_t oldbest = a->sv.best[a->game];
            if (s->lvl + 1 < SOKO_LEVELS) a->sv.soko_level = (uint8_t)(s->lvl + 1);   /* next game opens the next level */
            g_finish(a, 1);                         /* best = levels solved (saved if improved) */
            if (a->sv.best[a->game] == oldbest && a->sv.soko_level != old) g_save(a);
        }
    }
    else if (k == KEY_STAR) so_undo(s);
    else if (k == KEY_0) so_load(a, s->lvl);
    else if (k == KEY_1 && s->lvl > 0) { a->sv.soko_level = (uint8_t)(s->lvl - 1); so_load(a, s->lvl - 1); }
    else if (k == KEY_3 && s->lvl + 1 < SOKO_LEVELS && s->lvl < a->sv.best[a->game]) { a->sv.soko_level = (uint8_t)(s->lvl + 1); so_load(a, s->lvl + 1); }
}
static void so_draw(app_t *a) {
    soko_t *s = &a->u.so;
    int t = 224 / s->w; if (230 / s->h < t) t = 230 / s->h; if (t > 22) t = 22;
    int x0 = (LCD_W - t * s->w) / 2, y0 = 56 + (230 - t * s->h) / 2;
    for (int y = 0; y < s->h; y++) for (int x = 0; x < s->w; x++) {
        char c = s->m[y][x]; int px = x0 + x * t, py = y0 + y * t;
        if (c == '#') { g_fill(a, px, py, t, t, RGB(120,70,40)); g_fill(a, px + 1, py + 1, t - 2, t / 2 - 1, RGB(150,95,60)); continue; }
        if (c == ' ' && !(x == s->px && y == s->py)) {
            int inside = 0;                           /* floor only between walls on this row */
            for (int i = 0; i < x; i++) if (s->m[y][i] == '#') inside = 1;
            if (!inside) continue;
        }
        g_fill(a, px, py, t, t, RGB(215,205,180));
        if (c == '.' || c == '*') g_fill(a, px + t / 2 - 3, py + t / 2 - 3, 6, 6, RGB(220,50,50));
        if (c == '$' || c == '*') {
            uint16_t bc = c == '*' ? RGB(60,170,70) : RGB(200,140,50);
            g_fill(a, px + 2, py + 2, t - 4, t - 4, bc);
            g_fill(a, px + 4, py + t / 2 - 1, t - 8, 2, RGB(90,60,20));
        }
        if (x == s->px && y == s->py) {
            g_fill(a, px + t / 2 - t / 4, py + 2, t / 2, t / 3, RGB(240,200,160));
            g_fill(a, px + t / 4, py + t / 3 + 2, t / 2, t / 2 - 2, RGB(40,90,200));
        }
    }
    g_text(a, 6, 276, 228, 18, "* ביטול   0 התחלה   1/3 שלב", RGB(80,60,40), 13, ALIGN_CENTER_VMID);
}
const game_t game_soko = { "מחסנאי", "דחוף את כל הארגזים למטרות. * ביטול, 0 התחלה מחדש. 20 שלבים.",
    IC_SOKO, CAT_PUZZLE, 0, 0, RGB(245,238,220), RGB(120,80,40), so_init, so_key, 0, so_draw };
