/* Board games vs. the phone: Connect Four, Reversi (Othello), Checkers. */
#include "games.h"

/* ======================= 1. Connect Four (7x6) ======================= */
static int c4_drop_row(const uint8_t b[6][7], int col) {
    for (int r = 5; r >= 0; r--) if (!b[r][col]) return r;
    return -1;
}
static int c4_win(const uint8_t b[6][7], uint8_t p) {
    static const int8_t dr[4] = { 0, 1, 1, 1 }, dc[4] = { 1, 0, 1, -1 };
    for (int r = 0; r < 6; r++) for (int c = 0; c < 7; c++) if (b[r][c] == p) {
        for (int d = 0; d < 4; d++) {
            int k = 1;
            while (k < 4) {
                int nr = r + dr[d] * k, nc = c + dc[d] * k;
                if (nr < 0 || nr >= 6 || nc < 0 || nc >= 7 || b[nr][nc] != p) break;
                k++;
            }
            if (k == 4) return 1;
        }
    }
    return 0;
}
static int c4_full(const uint8_t b[6][7]) {
    for (int c = 0; c < 7; c++) if (!b[0][c]) return 0;
    return 1;
}
static void c4_init(app_t *a) { a->u.c4.col = 3; a->u.c4.think = 0; }
static void c4_key(app_t *a, int k) {
    c4_t *g = &a->u.c4; int d = g_dir(k);
    if (g->think) return;
    if (d == D_LEFT && g->col > 0) g->col--;
    else if (d == D_RIGHT && g->col < 6) g->col++;
    else if (g_is_ok(k) || d == D_DOWN) {
        int r = c4_drop_row(g->b, g->col);
        if (r < 0) return;
        g->b[r][g->col] = 1;
        a->score++;
        if (c4_win(g->b, 1)) { g_finish(a, 1); return; }
        if (c4_full(g->b)) { g_finish(a, 0); return; }
        g->think = 1;
        g_kick_ms(a, 450);
    }
}
static void c4_step(app_t *a) {
    c4_t *g = &a->u.c4;
    if (!g->think) return;
    g->think = 0;
    int best_c = -1, best_sc = -10000;
    static const int8_t ord[7] = { 3, 2, 4, 1, 5, 0, 6 };
    for (int i = 0; i < 7; i++) {
        int c = ord[i], r = c4_drop_row(g->b, c);
        if (r < 0) continue;
        g->b[r][c] = 2;
        if (c4_win(g->b, 2)) { best_c = c; g->b[r][c] = 0; break; }
        g->b[r][c] = 0;
        g->b[r][c] = 1;
        int blk = c4_win(g->b, 1);
        g->b[r][c] = 0;
        int sc = blk ? 5000 : (3 - (c > 3 ? c - 3 : 3 - c)) * 10 + (int)g_rnd(a, 7);
        if (r > 0) {
            g->b[r - 1][c] = 1;
            if (c4_win(g->b, 1)) sc -= 400;
            g->b[r - 1][c] = 0;
        }
        if (sc > best_sc) { best_sc = sc; best_c = c; }
    }
    if (best_c >= 0) {
        int r = c4_drop_row(g->b, best_c);
        g->b[r][best_c] = 2;
        if (c4_win(g->b, 2) || c4_full(g->b)) g_finish(a, 0);
    }
}
static void c4_draw(app_t *a) {
    c4_t *g = &a->u.c4;
    g_fill(a, 16 + g->col * 30 + 6, 54, 16, 12, RGB(240,60,60));
    g_fill(a, 12, 70, 216, 186, RGB(30,75,180));
    for (int r = 0; r < 6; r++) for (int c = 0; c < 7; c++) {
        uint8_t v = g->b[r][c];
        uint16_t col = v == 1 ? RGB(235,55,55) : v == 2 ? RGB(245,215,45) : RGB(15,25,45);
        g_fill(a, 18 + c * 30, 76 + r * 30, 24, 24, col);
    }
    g_text(a, 4, 266, 232, 24, g->think ? "הטלפון חושב..." : "ימינה/שמאלה עמודה, 5 הפל", C_WHITE, 14, ALIGN_CENTER_VMID);
}
const game_t game_c4 = { "ארבע בשורה", "צור רצף של 4 לפני הטלפון. 4/6 לבחור, 5 להפיל.",
    IC_C4, CAT_BOARD, 0, GF_WINS, RGB(15,25,45), RGB(30,75,180), c4_init, c4_key, c4_step, c4_draw };

/* ======================= 2. Reversi / Othello (8x8) ======================= */
static int rv_flips(const uint8_t b[8][8], int r, int c, uint8_t p, uint8_t out[8][8]) {
    if (b[r][c]) return 0;
    uint8_t opp = (uint8_t)(3 - p);
    int total = 0;
    for (int dr = -1; dr <= 1; dr++) for (int dc = -1; dc <= 1; dc++) if (dr || dc) {
        int nr = r + dr, nc = c + dc, cnt = 0;
        while (nr >= 0 && nr < 8 && nc >= 0 && nc < 8 && b[nr][nc] == opp) {
            nr += dr; nc += dc; cnt++;
        }
        if (cnt > 0 && nr >= 0 && nr < 8 && nc >= 0 && nc < 8 && b[nr][nc] == p) {
            total += cnt;
            if (out) {
                for (int k = 1; k <= cnt; k++) out[r + dr * k][c + dc * k] = p;
            }
        }
    }
    if (total && out) out[r][c] = p;
    return total;
}
static int rv_has_move(const uint8_t b[8][8], uint8_t p) {
    for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++)
        if (rv_flips(b, r, c, p, 0)) return 1;
    return 0;
}
static void rv_finish(app_t *a) {
    reversi_t *g = &a->u.rv;
    int p1 = 0, p2 = 0;
    for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++) {
        if (g->b[r][c] == 1) p1++; else if (g->b[r][c] == 2) p2++;
    }
    a->score = (uint32_t)p1;
    g_finish(a, p1 > p2);
}
static void rv_init(app_t *a) {
    reversi_t *g = &a->u.rv;
    g->b[3][3] = 2; g->b[3][4] = 1; g->b[4][3] = 1; g->b[4][4] = 2;
    g->cx = 2; g->cy = 3; g->think = 0;
}
static void rv_key(app_t *a, int k) {
    reversi_t *g = &a->u.rv; int d = g_dir(k);
    if (g->think) return;
    if (d == D_UP && g->cy) g->cy--; else if (d == D_DOWN && g->cy < 7) g->cy++;
    else if (d == D_LEFT && g->cx) g->cx--; else if (d == D_RIGHT && g->cx < 7) g->cx++;
    else if (g_is_ok(k)) {
        if (!rv_flips(g->b, g->cy, g->cx, 1, g->b)) return;
        a->score++;
        if (rv_has_move(g->b, 2)) { g->think = 1; g_kick_ms(a, 550); }
        else if (!rv_has_move(g->b, 1)) rv_finish(a);
    }
}
static void rv_step(app_t *a) {
    reversi_t *g = &a->u.rv;
    if (!g->think) return;
    g->think = 0;
    int br = -1, bc = -1, bsc = -1000;
    for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++) {
        int fl = rv_flips(g->b, r, c, 2, 0);
        if (!fl) continue;
        int corner = ((r == 0 || r == 7) && (c == 0 || c == 7)) ? 100 : 0;
        int edge = (r == 0 || r == 7 || c == 0 || c == 7) ? 15 : 0;
        int sc = corner + edge + fl * 3 + (int)g_rnd(a, 4);
        if (sc > bsc) { bsc = sc; br = r; bc = c; }
    }
    if (br >= 0) rv_flips(g->b, br, bc, 2, g->b);
    if (!rv_has_move(g->b, 1)) {
        if (rv_has_move(g->b, 2)) { g->think = 1; g_kick_ms(a, 550); }
        else rv_finish(a);
    }
}
static void rv_draw(app_t *a) {
    reversi_t *g = &a->u.rv;
    for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++) {
        int px = 8 + c * 28, py = 52 + r * 28;
        g_fill(a, px, py, 27, 27, RGB(25,115,50));
        if (c == g->cx && r == g->cy) {
            g_fill(a, px, py, 27, 2, RGB(255,220,40)); g_fill(a, px, py + 25, 27, 2, RGB(255,220,40));
            g_fill(a, px, py, 2, 27, RGB(255,220,40)); g_fill(a, px + 25, py, 2, 27, RGB(255,220,40));
        }
        uint8_t v = g->b[r][c];
        if (v) g_fill(a, px + 4, py + 4, 19, 19, v == 1 ? RGB(20,20,20) : C_WHITE);
        else if (!g->think && rv_flips(g->b, r, c, 1, 0)) g_fill(a, px + 11, py + 11, 5, 5, RGB(140,220,140));
    }
    g_text(a, 4, 278, 232, 18, g->think ? "הטלפון חושב..." : "אתה השחור: חצים לסמן, 5 להניח", C_WHITE, 14, ALIGN_CENTER_VMID);
}
const game_t game_reversi = { "רברסי", "הפוך את הכלים של הטלפון. תפוס פינות! 5 להניח.",
    IC_REVERSI, CAT_BOARD, 0, GF_WINS, RGB(15,50,25), RGB(25,100,45), rv_init, rv_key, rv_step, rv_draw };

/* ======================= 3. Checkers / Draughts (8x8) ======================= */
static int ck_own(uint8_t v, uint8_t p) { return p == 1 ? (v == 1 || v == 2) : (v == 3 || v == 4); }
static int ck_king(uint8_t v) { return v == 2 || v == 4; }
static int ck_try(uint8_t b[8][8], int r0, int c0, int r1, int c1, uint8_t p, int apply) {
    if (r1 < 0 || r1 >= 8 || c1 < 0 || c1 >= 8 || b[r1][c1]) return 0;
    uint8_t v = b[r0][c0];
    if (!ck_own(v, p)) return 0;
    int dr = r1 - r0, dc = c1 - c0, adr = dr < 0 ? -dr : dr, adc = dc < 0 ? -dc : dc;
    if (adr != adc || (adr != 1 && adr != 2)) return 0;
    if (!ck_king(v) && ((p == 1 && dr > 0) || (p == 2 && dr < 0))) return 0;
    int mr = (r0 + r1) / 2, mc = (c0 + c1) / 2;
    if (adr == 2 && !ck_own(b[mr][mc], (uint8_t)(3 - p))) return 0;
    if (apply) {
        b[r1][c1] = v; b[r0][c0] = 0;
        if (adr == 2) b[mr][mc] = 0;
        if (p == 1 && r1 == 0) b[r1][c1] = 2;
        if (p == 2 && r1 == 7) b[r1][c1] = 4;
    }
    return adr; /* 1 = step, 2 = capture */
}
static int ck_has_any(uint8_t b[8][8], uint8_t p) {
    for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++) if (ck_own(b[r][c], p)) {
        for (int dr = -2; dr <= 2; dr++) for (int dc = -2; dc <= 2; dc++)
            if (ck_try(b, r, c, r + dr, c + dc, p, 0)) return 1;
    }
    return 0;
}
static void ck_init(app_t *a) {
    checkers_t *g = &a->u.ck;
    for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++) if ((r + c) & 1) {
        if (r < 3) g->b[r][c] = 3;
        else if (r > 4) g->b[r][c] = 1;
    }
    g->cx = 2; g->cy = 5; g->sr = -1; g->think = 0;
}
static void ck_key(app_t *a, int k) {
    checkers_t *g = &a->u.ck; int d = g_dir(k);
    if (g->think) return;
    if (d == D_UP && g->cy) g->cy--; else if (d == D_DOWN && g->cy < 7) g->cy++;
    else if (d == D_LEFT && g->cx) g->cx--; else if (d == D_RIGHT && g->cx < 7) g->cx++;
    else if (k == KEY_0) g->sr = -1;
    else if (g_is_ok(k)) {
        if (ck_own(g->b[g->cy][g->cx], 1)) { g->sr = (int8_t)g->cy; g->sc = (int8_t)g->cx; return; }
        if (g->sr < 0) return;
        int mv = ck_try(g->b, g->sr, g->sc, g->cy, g->cx, 1, 1);
        if (!mv) { g->sr = -1; return; }
        g->sr = -1; a->score += (uint32_t)mv;
        if (!ck_has_any(g->b, 2)) { g_finish(a, 1); return; }
        g->think = 1; g_kick_ms(a, 550);
    }
}
static void ck_step(app_t *a) {
    checkers_t *g = &a->u.ck;
    if (!g->think) return;
    g->think = 0;
    int br0 = -1, bc0 = 0, br1 = 0, bc1 = 0, bsc = -1;
    for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++) if (ck_own(g->b[r][c], 2)) {
        for (int dr = -2; dr <= 2; dr++) for (int dc = -2; dc <= 2; dc++) {
            int mv = ck_try(g->b, r, c, r + dr, c + dc, 2, 0);
            if (!mv) continue;
            int sc = mv * 50 + (r + dr == 7 ? 20 : 0) + (int)g_rnd(a, 8);
            if (sc > bsc) { bsc = sc; br0 = r; bc0 = c; br1 = r + dr; bc1 = c + dc; }
        }
    }
    if (br0 >= 0) ck_try(g->b, br0, bc0, br1, bc1, 2, 1);
    if (!ck_has_any(g->b, 1)) g_finish(a, 0);
}
static void ck_draw(app_t *a) {
    checkers_t *g = &a->u.ck;
    for (int r = 0; r < 8; r++) for (int c = 0; c < 8; c++) {
        int px = 8 + c * 28, py = 52 + r * 28;
        uint16_t bg = ((r + c) & 1) ? RGB(140,90,50) : RGB(230,205,165);
        if (g->sr == r && g->sc == c) bg = RGB(90,175,90);
        g_fill(a, px, py, 28, 28, bg);
        if (c == g->cx && r == g->cy) {
            g_fill(a, px, py, 28, 2, RGB(220,40,40)); g_fill(a, px, py + 26, 28, 2, RGB(220,40,40));
            g_fill(a, px, py, 2, 28, RGB(220,40,40)); g_fill(a, px + 26, py, 2, 28, RGB(220,40,40));
        }
        uint8_t v = g->b[r][c];
        if (!v) continue;
        uint16_t col = (v <= 2) ? RGB(235,235,235) : RGB(35,35,35);
        g_fill(a, px + 5, py + 5, 18, 18, col);
        if (ck_king(v)) g_fill(a, px + 10, py + 10, 8, 8, RGB(240,195,30));
    }
    g_text(a, 4, 278, 232, 18, g->think ? "הטלפון חושב..." : "אתה הלבן: 5 לבחור כלי ו-5 להזיז", C_WHITE, 14, ALIGN_CENTER_VMID);
}
const game_t game_checkers = { "דמקה", "אכול את כלי הטלפון והגיע למלכה. 5 בחר/הזז, 0 ביטול.",
    IC_CHECKERS, CAT_BOARD, 0, GF_WINS, RGB(50,35,25), RGB(110,70,40), ck_init, ck_key, ck_step, ck_draw };
