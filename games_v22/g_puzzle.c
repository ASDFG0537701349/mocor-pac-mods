/* Puzzle games (key driven, no timer). */
#include "games.h"

/* ================= 2048 - port of mevdschee/2048.c (MIT) ================= */
static void g2_add_random(app_t *a) {                                   /* addRandom() */
    uint8_t (*b)[4] = a->u.g2.b, list[16][2], len = 0;
    for (int x = 0; x < 4; x++) for (int y = 0; y < 4; y++)
        if (!b[x][y]) { list[len][0] = (uint8_t)x; list[len][1] = (uint8_t)y; len++; }
    if (len) {
        uint32_t r = g_rnd(a, len);
        b[list[r][0]][list[r][1]] = (uint8_t)(g_rnd(a, 10) / 9 + 1);
    }
}
static uint8_t g2_find_target(uint8_t *arr, uint8_t x, uint8_t stop) {   /* findTarget() */
    if (x == 0) return x;
    for (uint8_t t = (uint8_t)(x - 1);; t--) {
        if (arr[t] != 0) return arr[t] != arr[x] ? (uint8_t)(t + 1) : t;
        if (t == stop) return t;
    }
}
static int g2_slide(uint8_t *arr, uint8_t *sh, uint32_t *score) {      /* slideArray() */
    int success = 0; uint8_t stop = 0;
    for (uint8_t x = 0; x < 4; x++) if (arr[x]) {
        uint8_t t = g2_find_target(arr, x, stop);
        if (t != x) {
            sh[x] = (uint8_t)(x - t);
            if (!arr[t]) arr[t] = arr[x];
            else if (arr[t] == arr[x]) { arr[t]++; *score += 1u << arr[t]; stop = (uint8_t)(t + 1); }
            arr[x] = 0; success = 1;
        }
    }
    return success;
}
static void g2_rotate(uint8_t b[4][4]) {                                /* rotateBoard() */
    for (int i = 0; i < 2; i++) for (int j = i; j < 3 - i; j++) {
        uint8_t tmp = b[i][j];
        b[i][j] = b[j][3 - i]; b[j][3 - i] = b[3 - i][3 - j]; b[3 - i][3 - j] = b[3 - j][i]; b[3 - j][i] = tmp;
    }
}
static int g2_move_up(app_t *a) {
    int s = 0;
    for (int x = 0; x < 4; x++) s |= g2_slide(a->u.g2.b[x], a->u.g2.shift[x], &a->score);
    return s;
}
static int g2_game_ended(uint8_t b[4][4]) {                             /* gameEnded() */
    for (int x = 0; x < 4; x++) for (int y = 0; y < 4; y++) {
        if (!b[x][y]) return 0;
        if (y < 3 && b[x][y] == b[x][y + 1]) return 0;
        if (x < 3 && b[x][y] == b[x + 1][y]) return 0;
    }
    return 1;
}
static void g2_init(app_t *a) {
    a->u.g2.anim = 0; a->u.g2.queued = -1;
    g2_add_random(a); g2_add_random(a);
}
static void g2_start_move(app_t *a, int d) {
    g2048_t *g = &a->u.g2;
    for (int x = 0; x < 4; x++) for (int y = 0; y < 4; y++) { g->prev[x][y] = g->b[x][y]; g->shift[x][y] = 0; }
    /* source: up=moveUp, left=rotate+up+3 rotates, down=2 rotates, right=3 rotates (x = column) */
    int rot = d == D_UP ? 0 : d == D_LEFT ? 1 : d == D_DOWN ? 2 : 3;
    for (int i = 0; i < rot; i++) { g2_rotate(g->b); g2_rotate(g->prev); }
    int ok = g2_move_up(a);
    for (int i = rot; i && i < 4; i++) { g2_rotate(g->b); g2_rotate(g->prev); g2_rotate(g->shift); }
    if (ok) { g->dir = (uint8_t)d; g->anim = 4; g_kick_ms(a, 30); }
}
static void g2_key(app_t *a, int k) {
    int d = g_dir(k);
    if (d == D_NONE) return;
    if (a->u.g2.anim) { a->u.g2.queued = (int8_t)d; return; }
    g2_start_move(a, d);
}
static void g2_step(app_t *a) {
    g2048_t *g = &a->u.g2;
    if (!g->anim) return;
    if (--g->anim > 0) { g_kick_ms(a, 30); return; }
    g2_add_random(a);
    if (g2_game_ended(g->b)) { g_finish(a, 0); return; }
    if (g->queued >= 0) { int q = g->queued; g->queued = -1; g2_start_move(a, q); }
}
static void g2_draw(app_t *a) {
    static const uint16_t col[12] = { RGB(205,193,180), RGB(238,228,218), RGB(237,224,200), RGB(242,177,121), RGB(245,149,99),
        RGB(246,124,95), RGB(246,94,59), RGB(237,207,114), RGB(237,204,97), RGB(237,200,80), RGB(237,197,63), RGB(237,194,46) };
    g2048_t *g = &a->u.g2;
    g_fill(a, 6, 62, 228, 228, RGB(187,173,160));
    for (int x = 0; x < 4; x++) for (int y = 0; y < 4; y++)
        g_fill(a, 10 + x * 56, 66 + y * 56, 52, 52, col[0]);
    for (int x = 0; x < 4; x++) for (int y = 0; y < 4; y++) {
        uint8_t e = g->anim ? g->prev[x][y] : g->b[x][y];
        if (!e) continue;
        int px = 10 + x * 56, py = 66 + y * 56;
        if (g->anim && g->shift[x][y]) {
            int dist = (int)g->shift[x][y] * 56 * (4 - (int)g->anim) / 4;
            if (g->dir == D_UP) py -= dist;
            else if (g->dir == D_DOWN) py += dist;
            else if (g->dir == D_LEFT) px -= dist;
            else px += dist;
        }
        g_fill(a, px, py, 52, 52, col[e < 12 ? e : 11]);
        uint32_t v = 1u << e;
        g_num(a, px, py, 52, 52, v, e <= 2 ? RGB(119,110,101) : C_WHITE, v < 100 ? 22 : v < 10000 ? 16 : 13, ALIGN_CENTER_VMID);
    }
}
const game_t game_2048 = { "2048", "חצים/2468 מזיזים את כל האריחים. אחד זהים והגע ל-2048.",
    IC_G2048, CAT_PUZZLE, 0, 0, RGB(250,248,239), RGB(143,122,102), g2_init, g2_key, g2_step, g2_draw };

/* ================= Fifteen - port of sgt-puzzles fifteen.c (MIT) ================= */
static int fi_parity(const uint8_t *t, int n) {                         /* perm_parity() */
    int r = 0;
    for (int i = 0; i < n - 1; i++) for (int j = i + 1; j < n; j++) if (t[i] > t[j]) r = !r;
    return r;
}
static int fi_done(const uint8_t *t) { for (int p = 0; p < 16; p++) if (t[p] != (p < 15 ? p + 1 : 0)) return 0; return 1; }
static void fi_init(app_t *a) {                                         /* new_game_desc() */
    uint8_t *t = a->u.fi.t, used[16];
    do {
        int x = 0, x1, x2, p1, p2, gap;
        for (int i = 0; i < 16; i++) { t[i] = 0xFF; used[i] = 0; }
        gap = (int)g_rnd(a, 16); t[gap] = 0; used[0] = 1;
        for (int i = 15; i > 2; i--) {
            int k = (int)g_rnd(a, (uint32_t)i), j;
            for (j = 0; j < 16; j++) if (!used[j] && (k-- == 0)) break;
            used[j] = 1;
            while (t[x] != 0xFF) x++;
            t[x] = (uint8_t)j;
        }
        while (t[x] != 0xFF) x++;
        x1 = x++;
        while (t[x] != 0xFF) x++;
        x2 = x;
        for (p1 = 0; used[p1]; p1++) {}
        for (p2 = p1 + 1; used[p2]; p2++) {}
        int parity = (((gap % 4) - 3) ^ ((gap / 4) - 3) ^ 17) & 1;       /* PARITY_P */
        t[x1] = (uint8_t)p1; t[x2] = (uint8_t)p2;
        if (fi_parity(t, 16) != parity) { t[x1] = (uint8_t)p2; t[x2] = (uint8_t)p1; }
        a->u.fi.gap = (uint8_t)gap;
    } while (fi_done(t));
}
static void fi_key(app_t *a, int k) {
    fifteen_t *f = &a->u.fi; int d = g_dir(k), gx = f->gap % 4, gy = f->gap / 4, nx = gx, ny = gy;
    /* default (flipped) cursor: "up" slides the tile below the gap upwards */
    if (d == D_UP) ny++; else if (d == D_DOWN) ny--; else if (d == D_LEFT) nx++; else if (d == D_RIGHT) nx--; else return;
    if (nx < 0 || nx > 3 || ny < 0 || ny > 3) return;
    int n = ny * 4 + nx;
    f->t[f->gap] = f->t[n]; f->t[n] = 0; f->gap = (uint8_t)n;
    a->score++;
    if (fi_done(f->t)) g_finish(a, 1);
}
static void fi_draw(app_t *a) {
    g_fill(a, 14, 66, 212, 212, RGB(70,60,50));
    for (int i = 0; i < 16; i++) {
        int px = 18 + (i % 4) * 52, py = 70 + (i / 4) * 52; uint8_t v = a->u.fi.t[i];
        if (!v) continue;
        g_fill(a, px, py, 48, 48, v == i + 1 ? RGB(120,190,120) : RGB(235,215,170));
        g_num(a, px, py, 48, 48, v, RGB(60,40,20), 22, ALIGN_CENTER_VMID);
    }
}
const game_t game_fifteen = { "פאזל 15", "חצים/2468 מחליקים אריח אל החור. סדר 1 עד 15.",
    IC_FIFTEEN, CAT_PUZZLE, 0, GF_LOWER, RGB(245,235,215), RGB(130,90,50), fi_init, fi_key, 0, fi_draw };

/* ================= Flip (lights out) - port of sgt-puzzles flip.c, CROSSES (MIT) ================= */
static void fl_press(uint8_t *g, int x, int y) {
    g[y * 5 + x] ^= 1;
    if (x > 0) g[y * 5 + x - 1] ^= 1;
    if (x < 4) g[y * 5 + x + 1] ^= 1;
    if (y > 0) g[(y - 1) * 5 + x] ^= 1;
    if (y < 4) g[(y + 1) * 5 + x] ^= 1;
}
static void fl_init(app_t *a) {                                         /* new_game_desc() */
    flip_t *f = &a->u.fl; int on;
    do {
        g_zero(f->g, 25);
        for (int i = 0; i < 25; i++) if (g_rnd(a, 2)) fl_press(f->g, i % 5, i / 5);
        on = 0; for (int i = 0; i < 25; i++) on |= f->g[i];
    } while (!on);
    f->cx = f->cy = 2;
}
static void fl_key(app_t *a, int k) {
    flip_t *f = &a->u.fl; int d = g_dir(k);
    if (d == D_UP && f->cy) f->cy--; else if (d == D_DOWN && f->cy < 4) f->cy++;
    else if (d == D_LEFT && f->cx) f->cx--; else if (d == D_RIGHT && f->cx < 4) f->cx++;
    else if (g_is_ok(k)) {
        int on = 0;
        fl_press(f->g, f->cx, f->cy); a->score++;
        for (int i = 0; i < 25; i++) on |= f->g[i];
        if (!on) g_finish(a, 1);
    }
}
static void fl_draw(app_t *a) {
    flip_t *f = &a->u.fl;
    for (int i = 0; i < 25; i++) {
        int x = i % 5, y = i / 5, px = 12 + x * 44, py = 64 + y * 44;
        if (x == f->cx && y == f->cy) g_fill(a, px - 2, py - 2, 44, 44, RGB(255,80,80));
        g_fill(a, px, py, 40, 40, f->g[i] ? RGB(250,220,80) : RGB(50,60,80));
    }
}
const game_t game_flip = { "כבה את האורות", "חצים לבחירה, 5 הופך משבצת ושכנותיה. כבה הכול.",
    IC_FLIP, CAT_PUZZLE, 0, GF_LOWER, RGB(25,30,45), RGB(60,70,110), fl_init, fl_key, 0, fl_draw };

/* ================= SameGame - port of sgt-puzzles samegame.c (MIT), 10x10, 3 colours ================= */
#define SG_W 10
#define SG_H 10
static int sg_select(same_t *s, int x, int y) {                         /* flood-select same colour */
    uint8_t stk[100]; int sp = 0, n = 0, c = s->c[y][x];
    g_zero(s->sel, sizeof(s->sel));
    if (!c) return 0;
    stk[sp++] = (uint8_t)(y * SG_W + x); s->sel[y][x] = 1;
    while (sp) {
        int p = stk[--sp], px = p % SG_W, py = p / SG_W; n++;
        static const int8_t dx[4] = { 1, -1, 0, 0 }, dy[4] = { 0, 0, 1, -1 };
        for (int d = 0; d < 4; d++) {
            int qx = px + dx[d], qy = py + dy[d];
            if (qx < 0 || qx >= SG_W || qy < 0 || qy >= SG_H || s->sel[qy][qx] || s->c[qy][qx] != c) continue;
            s->sel[qy][qx] = 1; stk[sp++] = (uint8_t)(qy * SG_W + qx);
        }
    }
    return n;
}
static void sg_init(app_t *a) {
    same_t *s = &a->u.sa;
    for (int y = 0; y < SG_H; y++) for (int x = 0; x < SG_W; x++) s->c[y][x] = (uint8_t)(1 + g_rnd(a, 3));
    s->cx = 4; s->cy = 9;
}
static void sg_key(app_t *a, int k) {
    same_t *s = &a->u.sa; int d = g_dir(k);
    if (d == D_UP && s->cy) s->cy--; else if (d == D_DOWN && s->cy < SG_H - 1) s->cy++;
    else if (d == D_LEFT && s->cx) s->cx--; else if (d == D_RIGHT && s->cx < SG_W - 1) s->cx++;
    else if (g_is_ok(k)) {
        int n = sg_select(s, s->cx, s->cy);
        if (n < 2) return;
        for (int y = 0; y < SG_H; y++) for (int x = 0; x < SG_W; x++) if (s->sel[y][x]) s->c[y][x] = 0;
        if (n > 2) a->score += (uint32_t)((n - 2) * (n - 2));           /* npoints(), scoresub 2 */
        int done;                                                       /* sg_snuggle() */
        do { done = 0;
            for (int x = 0; x < SG_W; x++) for (int y = SG_H - 1; y > 0; y--)
                if (!s->c[y][x] && s->c[y - 1][x]) { s->c[y][x] = s->c[y - 1][x]; s->c[y - 1][x] = 0; done++; }
        } while (done);
        do { done = 0;
            for (int x = 0; x < SG_W - 1; x++) {
                int e0 = 1, e1 = 1;
                for (int y = 0; y < SG_H; y++) { if (s->c[y][x]) e0 = 0; if (s->c[y][x + 1]) e1 = 0; }
                if (e0 && !e1) { done++; for (int y = 0; y < SG_H; y++) { s->c[y][x] = s->c[y][x + 1]; s->c[y][x + 1] = 0; } }
            }
        } while (done);
        g_zero(s->sel, sizeof(s->sel));
        int complete = 1, impossible = 1;                               /* sg_check() */
        for (int x = 0; x < SG_W; x++) for (int y = 0; y < SG_H; y++) {
            if (!s->c[y][x]) continue;
            complete = 0;
            if (x + 1 < SG_W && s->c[y][x] == s->c[y][x + 1]) impossible = 0;
            if (y + 1 < SG_H && s->c[y][x] == s->c[y + 1][x]) impossible = 0;
        }
        if (complete || impossible) g_finish(a, complete);
    }
}
static void sg_draw(app_t *a) {
    static const uint16_t col[4] = { RGB(20,20,30), RGB(230,70,70), RGB(70,170,240), RGB(250,210,60) };
    same_t *s = &a->u.sa;
    sg_select(s, s->cx, s->cy);
    for (int y = 0; y < SG_H; y++) for (int x = 0; x < SG_W; x++) {
        int px = 10 + x * 22, py = 56 + y * 23;
        if (s->sel[y][x] && s->c[y][x]) g_fill(a, px, py, 22, 22, C_WHITE);
        g_fill(a, px + 2, py + 2, 18, 18, col[s->c[y][x]]);
    }
    g_fill(a, 10 + s->cx * 22 + 8, 56 + s->cy * 23 + 8, 6, 6, C_BLACK);
}
const game_t game_same = { "קבוצות צבע", "חצים לבחירה, 5 מוחק קבוצה של 2 ומעלה. קבוצה גדולה = יותר נקודות.",
    IC_SAME, CAT_PUZZLE, 0, 0, RGB(20,20,30), RGB(120,60,140), sg_init, sg_key, 0, sg_draw };

/* ================= Minesweeper (v16 hub, 9x9 / 10 mines, first click is safe) ================= */
static void mi_place(app_t *a, int sx, int sy) {
    mines_t *m = &a->u.mi; int placed = 0;
    g_zero(m->v, sizeof(m->v));
    while (placed < 10) {
        int x = (int)g_rnd(a, 9), y = (int)g_rnd(a, 9);
        if (m->v[y][x] == 9 || (x - sx <= 1 && sx - x <= 1 && y - sy <= 1 && sy - y <= 1)) continue;
        m->v[y][x] = 9; placed++;
    }
    for (int y = 0; y < 9; y++) for (int x = 0; x < 9; x++) if (m->v[y][x] != 9) {
        uint8_t c = 0;
        for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
            int nx = x + dx, ny = y + dy;
            if (nx >= 0 && nx < 9 && ny >= 0 && ny < 9 && m->v[ny][nx] == 9) c++;
        }
        m->v[y][x] = c;
    }
}
static void mi_init(app_t *a) { a->u.mi.cx = a->u.mi.cy = 4; a->u.mi.first = 1; a->score = 10; }
static void mi_open(app_t *a, int x0, int y0) {
    mines_t *m = &a->u.mi; int sp = 0;
    if (m->s[y0][x0]) return;
    if (m->v[y0][x0] == 9) { m->s[y0][x0] = 1; g_finish(a, 0); return; }
    m->s[y0][x0] = 1; m->stk[sp++] = (uint8_t)(y0 * 9 + x0);
    while (sp) {
        int p = m->stk[--sp], x = p % 9, y = p / 9;
        if (m->v[y][x]) continue;
        for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
            int nx = x + dx, ny = y + dy;
            if (nx < 0 || nx >= 9 || ny < 0 || ny >= 9 || m->s[ny][nx]) continue;
            m->s[ny][nx] = 1; m->stk[sp++] = (uint8_t)(ny * 9 + nx);
        }
    }
    int left = 0;
    for (int y = 0; y < 9; y++) for (int x = 0; x < 9; x++) if (m->s[y][x] != 1 && m->v[y][x] != 9) left++;
    if (!left) g_finish(a, 1);
}
static void mi_key(app_t *a, int k) {
    mines_t *m = &a->u.mi; int d = g_dir(k);
    if (d == D_LEFT && m->cx) m->cx--; else if (d == D_RIGHT && m->cx < 8) m->cx++;
    else if (d == D_UP && m->cy) m->cy--; else if (d == D_DOWN && m->cy < 8) m->cy++;
    else if (g_is_ok(k)) {
        if (m->s[m->cy][m->cx] == 2) return;
        if (m->first) { mi_place(a, m->cx, m->cy); m->first = 0; }
        mi_open(a, m->cx, m->cy);
    } else if (k == KEY_HASH || k == KEY_STAR || k == KEY_0) {
        uint8_t *s = &m->s[m->cy][m->cx];
        if (*s == 0) { *s = 2; m->flags++; } else if (*s == 2) { *s = 0; m->flags--; }
        a->score = m->flags <= 10 ? 10u - m->flags : 0;
    }
}
static void mi_draw(app_t *a) {
    static const uint16_t nc[9] = { 0, RGB(30,60,200), RGB(30,130,40), RGB(200,30,30), RGB(20,20,120), RGB(120,20,20), RGB(20,120,120), RGB(0,0,0), RGB(90,90,90) };
    mines_t *m = &a->u.mi;
    for (int y = 0; y < 9; y++) for (int x = 0; x < 9; x++) {
        int px = 12 + x * 24, py = 60 + y * 24; uint8_t s = m->s[y][x], v = m->v[y][x];
        uint16_t bg = s == 1 ? RGB(235,235,235) : RGB(150,155,170);
        if (x == m->cx && y == m->cy) g_fill(a, px - 1, py - 1, 24, 24, RGB(255,200,40));
        g_fill(a, px, py, 22, 22, bg);
        if (s == 2) { g_fill(a, px + 8, py + 4, 3, 14, C_BLACK); g_fill(a, px + 11, py + 4, 7, 6, RGB(220,40,40)); }
        else if (s == 1 || (a->over && v == 9)) {
            if (v == 9) g_fill(a, px + 5, py + 5, 12, 12, RGB(20,20,20));
            else if (v) g_num(a, px, py, 22, 22, v, nc[v], 15, ALIGN_CENTER_VMID);
        }
    }
}
const game_t game_mines = { "שולה מוקשים", "חצים לבחירה, 5 חשיפה, # או * דגל. הלחיצה הראשונה בטוחה.",
    IC_MINES, CAT_PUZZLE, 0, GF_WINS, RGB(210,212,218), RGB(70,90,110), mi_init, mi_key, 0, mi_draw };

/* ================= Sudoku (generate a full grid, then remove clues while the solution stays unique) ================= */
static uint16_t su_free(const uint8_t *g, int i) {
    int r = i / 9, c = i % 9, b = (r / 3) * 27 + (c / 3) * 3; uint16_t m = 0;
    for (int k = 0; k < 9; k++) {
        uint8_t v1 = g[r * 9 + k] & 15, v2 = g[k * 9 + c] & 15, v3 = g[b + (k / 3) * 9 + k % 3] & 15;
        m |= (uint16_t)((1u << v1) | (1u << v2) | (1u << v3));   /* bit 0 (empty) is masked below */
    }
    return (uint16_t)(~m & 0x3FE);
}
/* Iterative backtracking with fewest-candidates cell choice. Counts solutions up to 'limit';
 * on reaching it, g holds the last solution found. rnd: try candidates in random order. */
static int su_count(app_t *a, uint8_t *g, int limit, int rnd) {
    uint8_t cell[81]; uint16_t cand[81]; int d = 0, n = 0;
    for (;;) {
        int best = -1, bc = 10; uint16_t bm = 0;
        for (int i = 0; i < 81; i++) if (!g[i]) {
            uint16_t m = su_free(g, i); int c = 0;
            for (uint16_t t = m; t; t &= (uint16_t)(t - 1)) c++;
            if (c < bc) { bc = c; best = i; bm = m; if (!c) break; }
        }
        if (best < 0) { if (++n >= limit) return n; }
        else if (bc) { cell[d] = (uint8_t)best; cand[d] = bm; d++; }
        for (;;) {                                                       /* advance / backtrack */
            if (!d) return n;
            int i = cell[d - 1];
            g[i] = 0;
            if (!cand[d - 1]) { d--; continue; }
            int pick = 0, cnt = 0, v = 1;
            for (uint16_t t = cand[d - 1]; t; t &= (uint16_t)(t - 1)) cnt++;
            if (rnd) pick = (int)g_rnd(a, (uint32_t)cnt);
            for (;; v++) if ((cand[d - 1] >> v) & 1) { if (!pick) break; pick--; }
            cand[d - 1] &= (uint16_t)~(1u << v);
            g[i] = (uint8_t)v;
            break;
        }
    }
}
static void su_init(app_t *a) {
    sudoku_t *s = &a->u.su; uint8_t order[81], tmp[81]; int givens = 81;
    g_zero(s->sol, 81);
    su_count(a, s->sol, 1, 1);
    for (int i = 0; i < 81; i++) { s->g[i] = s->sol[i]; order[i] = (uint8_t)i; }
    for (int i = 80; i > 0; i--) { int j = (int)g_rnd(a, (uint32_t)i + 1); uint8_t t = order[i]; order[i] = order[j]; order[j] = t; }
    for (int k = 0; k < 81 && givens > 30; k++) {
        int i = order[k]; uint8_t keep = s->g[i];
        s->g[i] = 0;
        for (int j = 0; j < 81; j++) tmp[j] = s->g[j];
        if (su_count(a, tmp, 2, 0) != 1) s->g[i] = keep; else givens--;
    }
    for (int i = 0; i < 81; i++) if (s->g[i]) s->g[i] |= 0x10;          /* given clue */
    s->cx = s->cy = 4;
    a->score = (uint32_t)(81 - givens);
}
static int su_conflict(const uint8_t *g, int i) {
    int r = i / 9, c = i % 9, b = (r / 3) * 27 + (c / 3) * 3, v = g[i] & 15;
    if (!v) return 0;
    for (int k = 0; k < 9; k++) {
        int p1 = r * 9 + k, p2 = k * 9 + c, p3 = b + (k / 3) * 9 + k % 3;
        if ((p1 != i && (g[p1] & 15) == v) || (p2 != i && (g[p2] & 15) == v) || (p3 != i && (g[p3] & 15) == v)) return 1;
    }
    return 0;
}
static void su_key(app_t *a, int k) {
    sudoku_t *s = &a->u.su; int i = s->cy * 9 + s->cx;
    if (k == KEY_UP) { if (s->cy) s->cy--; }
    else if (k == KEY_DOWN) { if (s->cy < 8) s->cy++; }
    else if (k == KEY_LEFT) { if (s->cx) s->cx--; }
    else if (k == KEY_RIGHT) { if (s->cx < 8) s->cx++; }
    else if (!(s->g[i] & 0x10) && ((k >= KEY_1 && k <= KEY_9) || k == KEY_0 || k == KEY_STAR || k == KEY_HASH)) {
        s->g[i] = (k >= KEY_1 && k <= KEY_9) ? (uint8_t)(k - KEY_1 + 1) : 0;
        int empty = 0, ok = 1;
        for (int j = 0; j < 81; j++) { if (!(s->g[j] & 15)) empty++; if ((s->g[j] & 15) != s->sol[j]) ok = 0; }
        a->score = (uint32_t)empty;
        if (ok) g_finish(a, 1);
    }
}
static void su_draw(app_t *a) {
    sudoku_t *s = &a->u.su;
    g_fill(a, 6, 56, 228, 228, RGB(40,40,60));
    for (int i = 0; i < 81; i++) {
        int x = i % 9, y = i / 9, px = 8 + x * 25 + x / 3, py = 58 + y * 25 + y / 3; uint8_t v = s->g[i];
        uint16_t bg = (x == s->cx && y == s->cy) ? RGB(255,225,120) : (x == s->cx || y == s->cy) ? RGB(225,232,245) : C_WHITE;
        g_fill(a, px, py, 24, 24, bg);
        if (v & 15) g_num(a, px, py, 24, 24, v & 15, (v & 0x10) ? C_BLACK : su_conflict(s->g, i) ? RGB(220,30,30) : RGB(30,80,200),
                          (v & 0x10) ? 16 : 15, ALIGN_CENTER_VMID);
    }
}
const game_t game_sudoku = { "סודוקו", "חצים (לא ספרות) לתנועה, 1-9 מילוי, 0 מחיקה. לכל לוח פתרון יחיד.",
    IC_SUDOKU, CAT_PUZZLE, 0, GF_WINS, RGB(236,238,244), RGB(60,80,140), su_init, su_key, 0, su_draw };
