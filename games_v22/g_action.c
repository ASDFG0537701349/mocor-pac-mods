/* Action games (timer driven). */
#include "games.h"

/* ======================= Snake (v16 hub, now real-time) ======================= */
static void sn_food(app_t *a) {
    snake_t *s = &a->u.sn;
    for (int t = 0; t < 200; t++) {
        uint8_t fx = (uint8_t)g_rnd(a, 16), fy = (uint8_t)g_rnd(a, 16); int hit = 0;
        for (uint16_t i = 0; i < s->len; i++) if (s->x[i] == fx && s->y[i] == fy) { hit = 1; break; }
        if (!hit) { s->fx = fx; s->fy = fy; return; }
    }
}
static void sn_bonus_spawn(app_t *a) {
    snake_t *s = &a->u.sn;
    for (int t = 0; t < 200; t++) {
        uint8_t bx = (uint8_t)g_rnd(a, 16), by = (uint8_t)g_rnd(a, 16);
        int hit = (bx == s->fx && by == s->fy);
        for (uint16_t i = 0; !hit && i < s->len; i++) if (s->x[i] == bx && s->y[i] == by) hit = 1;
        if (!hit) { s->bx = bx; s->by = by; s->b_ticks = 180; return; }
    }
}
static void sn_init(app_t *a) {
    static const uint8_t spd_tbl[4] = { 7, 10, 4, 2 };
    snake_t *s = &a->u.sn;
    s->len = 3; s->dir = s->ndir = D_RIGHT;
    s->speed = spd_tbl[a->sv.sn_speed & 3];
    s->level = 1; s->grow_pend = 0; s->b_ticks = 0; s->eaten = 0;
    for (int i = 0; i < 3; i++) { s->x[i] = (uint8_t)(8 - i); s->y[i] = 8; }
    sn_food(a);
}
static void sn_key(app_t *a, int k) {
    snake_t *s = &a->u.sn; int d = g_dir(k);
    if (d != D_NONE && ((d ^ 2) != s->dir)) s->ndir = (uint8_t)d;
}
static void sn_step(app_t *a) {
    snake_t *s = &a->u.sn;
    if (s->b_ticks > 0) s->b_ticks--;
    if (++s->wait < s->speed) return;
    s->wait = 0; s->dir = s->ndir;
    int nx = (int)s->x[0] + (s->dir == D_RIGHT) - (s->dir == D_LEFT);
    int ny = (int)s->y[0] + (s->dir == D_DOWN) - (s->dir == D_UP);
    if (a->sv.sn_walls) {
        if (nx < 0 || nx >= 16 || ny < 0 || ny >= 16) { g_finish(a, 0); return; }
    } else {
        nx = (nx + 16) & 15; ny = (ny + 16) & 15;
    }
    for (uint16_t i = 0; i + 1 < s->len; i++) if (s->x[i] == nx && s->y[i] == ny) { g_finish(a, 0); return; }
    int eat = (nx == s->fx && ny == s->fy);
    int eat_b = (s->b_ticks > 0 && nx == s->bx && ny == s->by);
    if (eat) s->grow_pend = (uint8_t)(s->grow_pend + (a->sv.sn_grow ? 2 : 1));
    if (eat_b && s->grow_pend < 200) s->grow_pend++;
    if (s->grow_pend && s->len < 250) { s->len++; s->grow_pend--; }
    for (int i = (int)s->len - 1; i > 0; i--) { s->x[i] = s->x[i - 1]; s->y[i] = s->y[i - 1]; }
    s->x[0] = (uint8_t)nx; s->y[0] = (uint8_t)ny;
    if (eat_b) {
        a->score += 20u + ((uint32_t)s->b_ticks * 80u) / 180u;
        s->b_ticks = 0;
    }
    if (eat) {
        a->score += a->sv.sn_grow ? 20u : 10u;
        s->eaten++;
        s->level = (uint8_t)(1 + (s->len - 3) / 5);
        uint8_t min_spd = (a->sv.sn_speed == 3) ? 1 : 2;
        if ((s->eaten & 3u) == 0 && s->speed > min_spd) s->speed--;
        sn_food(a);
        if ((s->eaten % 5u) == 0 && s->b_ticks == 0) sn_bonus_spawn(a);
    }
}
static void sn_draw(app_t *a) {
    static const char *const ranks[4] = { "מתחיל", "זריז", "נחש על", "אלוף" };
    snake_t *s = &a->u.sn;
    if (a->sv.sn_walls) g_fill(a, 6, 58, 228, 228, RGB(200,50,50));
    g_fill(a, 8, 60, 224, 224, RGB(10,15,10));
    g_fill(a, 8 + s->fx * 14 + 2, 60 + s->fy * 14 + 2, 10, 10, RGB(240,60,60));
    if (s->b_ticks > 0 && (s->b_ticks > 40 || (s->b_ticks & 4))) {
        g_fill(a, 8 + s->bx * 14 + 1, 60 + s->by * 14 + 1, 12, 12, RGB(255,215,0));
        g_fill(a, 8 + s->bx * 14 + 4, 60 + s->by * 14 + 4, 6, 6, RGB(255,255,220));
    }
    for (uint16_t i = 0; i < s->len; i++)
        g_fill(a, 8 + s->x[i] * 14 + 1, 60 + s->y[i] * 14 + 1, 12, 12, i ? RGB(60,200,60) : RGB(160,255,160));
    int rk = (s->level >= 7) ? 3 : (s->level >= 4) ? 2 : (s->level >= 2) ? 1 : 0;
    if (s->b_ticks > 0) {
        int bw = (s->b_ticks * 38) / 180;
        g_fill(a, 88, 286, 38, 5, RGB(40,55,40));
        if (bw > 0) g_fill(a, 88, 286, bw, 5, RGB(255,215,0));
    }
    g_text(a, 130, 281, 102, 15, ranks[rk], RGB(180,255,180), 12, ALIGN_RIGHT_VMID);
    g_text(a, 46, 281, 42, 15, "שלב", C_WHITE, 12, ALIGN_RIGHT_VMID);
    g_num(a, 8, 281, 36, 15, s->level, RGB(255,230,150), 12, ALIGN_LEFT_VMID);
}
const game_t game_snake = { "נחש", "חצים לכיוון, 0: הגדרות נחש (מהירות/קירות).",
    IC_SNAKE, CAT_ACTION, 3, 0, RGB(20,30,20), RGB(40,110,40), sn_init, sn_key, sn_step, sn_draw };

/* ================= Falling blocks - port of jserv/tetris game.c (MIT) ================= */
#define BW 12
#define BH 20
#define LEVEL_MAX 25
#define TDELTA(l) ((LEVEL_MAX - (l) + 1) * 3)
/* positions[TOTAL_BLOCKS][TOTAL_DEGREES] from game.c, packed (x<<4|y) */
static const uint8_t k_pos[7][4][4] = {
    {{0x11,0x21,0x12,0x22},{0x11,0x21,0x12,0x22},{0x11,0x21,0x12,0x22},{0x11,0x21,0x12,0x22}}, /* SQUARE */
    {{0x01,0x11,0x21,0x31},{0x20,0x21,0x22,0x23},{0x01,0x11,0x21,0x31},{0x20,0x21,0x22,0x23}}, /* LINE */
    {{0x20,0x11,0x21,0x31},{0x20,0x21,0x22,0x31},{0x22,0x11,0x21,0x31},{0x20,0x21,0x22,0x11}}, /* TEE */
    {{0x20,0x11,0x21,0x12},{0x11,0x21,0x22,0x32},{0x20,0x11,0x21,0x12},{0x11,0x21,0x22,0x32}}, /* ZEE_1 */
    {{0x10,0x11,0x21,0x22},{0x11,0x21,0x02,0x12},{0x10,0x11,0x21,0x22},{0x11,0x21,0x02,0x12}}, /* ZEE_2 */
    {{0x10,0x11,0x12,0x22},{0x11,0x21,0x31,0x12},{0x10,0x20,0x21,0x22},{0x20,0x01,0x11,0x21}}, /* ELL_1 */
    {{0x20,0x21,0x22,0x12},{0x10,0x11,0x21,0x31},{0x10,0x20,0x11,0x12},{0x01,0x11,0x21,0x22}}, /* ELL_2 */
};
static const uint16_t k_bcol[8] = { RGB(25,25,35), RGB(220,220,0), RGB(0,220,220), RGB(180,0,220),
    RGB(0,200,0), RGB(220,0,0), RGB(240,140,0), RGB(40,90,230) };

static int bl_test(blocks_t *b, int ox, int oy, int t, int o) {          /* test_movement() */
    for (int i = 0; i < 4; i++) {
        int x = ox + (k_pos[t][o][i] >> 4), y = oy + (k_pos[t][o][i] & 15);
        if (y + 1 < 0 || y + 1 > BH + 1 || x + 1 < 0 || x + 1 > BW + 1) return 0;
        if (b->board[y + 1][x + 1]) return 0;
    }
    return 1;
}
static void bl_init(app_t *a) {                                         /* reset_game_board() */
    blocks_t *b = &a->u.bl;
    for (int y = 0; y < BH + 2; y++) for (int x = 0; x < BW + 2; x++)
        b->board[y][x] = (y == 0 || y == BH + 1 || x == 0 || x == BW + 1) ? 0xFF : 0;
    b->next = (uint8_t)g_rnd(a, 7); b->next_orient = (uint8_t)g_rnd(a, 4);
    b->level = 1; b->timeout = 800; b->acc = 0;
    b->grounded = 0; b->lock_acc = 0; b->lock_resets = 0;
}
static void bl_freeze_clear(app_t *a) {                 /* freeze_block() + clear_even_rows() */
    blocks_t *b = &a->u.bl; int n = 0;
    for (int i = 0; i < 4; i++) {
        int x = b->ox + (k_pos[b->type][b->orient][i] >> 4), y = b->oy + (k_pos[b->type][b->orient][i] & 15);
        b->board[y + 1][x + 1] = (uint8_t)(b->type + 1);
    }
    for (int r = BH; r >= 1; ) {
        int full = 1;
        for (int c = 1; c <= BW; c++) if (!b->board[r][c]) { full = 0; break; }
        if (!full) { r--; continue; }
        n++;
        for (int rr = r; rr > 1; rr--) for (int c = 1; c <= BW; c++) b->board[rr][c] = b->board[rr - 1][c];
        for (int c = 1; c <= BW; c++) b->board[1][c] = 0;
    }
    if (n) {                                                            /* update_score_level() */
        a->score += (uint32_t)(b->level * n * n * 10);
        b->total += (uint16_t)n; b->rows += (uint16_t)n;
        b->level = (uint16_t)(1 + b->total / 5);
        int nt = 800 - (int)b->total * 18;
        if (nt < 150) nt = 150;
        b->timeout = (int16_t)nt;
    }
    b->has = 0; b->grounded = 0; b->lock_acc = 0; b->lock_resets = 0;
}
static void bl_gravity(app_t *a) {                                      /* worker_thread() body */
    blocks_t *b = &a->u.bl;
    if (!b->has) {
        b->type = b->next; b->orient = b->next_orient;
        b->next = (uint8_t)g_rnd(a, 7); b->next_orient = (uint8_t)g_rnd(a, 4);
        b->ox = 4; b->oy = 0;
        b->grounded = 0; b->lock_acc = 0; b->lock_resets = 0;
        if (!bl_test(b, b->ox, b->oy, b->type, b->orient)) { g_finish(a, 0); return; }
        b->has = 1;
    } else if (bl_test(b, b->ox, b->oy + 1, b->type, b->orient)) {
        b->oy++;
        b->grounded = 0; b->lock_acc = 0;
    } else {
        b->grounded = 1;
    }
}
static void bl_step(app_t *a) {
    blocks_t *b = &a->u.bl;
    if (b->has && !bl_test(b, b->ox, b->oy + 1, b->type, b->orient)) {
        b->grounded = 1;
        b->lock_acc += 50;
        if (b->lock_acc >= 450) {
            bl_freeze_clear(a);
            b->acc = (int16_t)(b->timeout - 100);
        }
        return;
    }
    b->grounded = 0; b->lock_acc = 0;
    b->acc += 50;
    if (b->acc >= b->timeout) { b->acc = 0; bl_gravity(a); }
}
static void bl_reset_lock(blocks_t *b) {
    if (b->grounded && b->lock_resets < 8) { b->lock_acc = 0; b->lock_resets++; }
}
static void bl_key(app_t *a, int k) {                                   /* main_loop() */
    blocks_t *b = &a->u.bl; int d = g_dir(k);
    if (!b->has) return;
    if (d == D_LEFT && bl_test(b, b->ox - 1, b->oy, b->type, b->orient)) {
        b->ox--; bl_reset_lock(b);
    } else if (d == D_RIGHT && bl_test(b, b->ox + 1, b->oy, b->type, b->orient)) {
        b->ox++; bl_reset_lock(b);
    } else if (d == D_DOWN && bl_test(b, b->ox, b->oy + 1, b->type, b->orient)) {
        b->oy++; a->score += 1; b->acc = 0; b->grounded = 0; b->lock_acc = 0;
    } else if (d == D_UP) {                                             /* instant hard drop + bonus */
        int dropped = 0;
        while (bl_test(b, b->ox, b->oy + 1, b->type, b->orient)) { b->oy++; dropped++; }
        a->score += (uint32_t)(dropped * 2 * b->level);
        bl_freeze_clear(a);
        b->acc = (int16_t)(b->timeout - 100);
    } else if (g_is_ok(k)) {                                            /* rotate with wall kick */
        int o = (b->orient + 3) & 3;
        static const int8_t kicks[3] = { 0, -1, 1 };
        for (int i = 0; i < 3; i++) {
            if (bl_test(b, b->ox + kicks[i], b->oy, b->type, o)) {
                b->ox = (int8_t)(b->ox + kicks[i]);
                b->orient = (uint8_t)o;
                bl_reset_lock(b);
                break;
            }
        }
    }
}
static void bl_draw(app_t *a) {
    blocks_t *b = &a->u.bl;
    g_fill(a, 6, 54, BW * 12 + 4, BH * 12 + 2, RGB(70,70,90));
    for (int y = 0; y < BH; y++) for (int x = 0; x < BW; x++) {
        uint8_t v = b->board[y + 1][x + 1];
        g_fill(a, 8 + x * 12, 55 + y * 12, 11, 11, k_bcol[v & 7]);
    }
    if (b->has) for (int i = 0; i < 4; i++) {
        int x = b->ox + (k_pos[b->type][b->orient][i] >> 4), y = b->oy + (k_pos[b->type][b->orient][i] & 15);
        g_fill(a, 8 + x * 12, 55 + y * 12, 11, 11, k_bcol[(b->type + 1) & 7]);
    }
    g_text(a, 160, 56, 76, 20, "הבא", C_WHITE, 14, ALIGN_CENTER_VMID);
    g_fill(a, 166, 78, 64, 56, RGB(40,40,60));
    for (int i = 0; i < 4; i++)
        g_fill(a, 170 + (k_pos[b->next][b->next_orient][i] >> 4) * 13, 82 + (k_pos[b->next][b->next_orient][i] & 15) * 12,
               12, 11, k_bcol[(b->next + 1) & 7]);
    g_text(a, 160, 146, 76, 20, "שלב", C_WHITE, 14, ALIGN_CENTER_VMID);
    g_num(a, 160, 166, 76, 24, b->level, RGB(255,230,150), 18, ALIGN_CENTER_VMID);
    g_text(a, 160, 196, 76, 20, "שורות", C_WHITE, 14, ALIGN_CENTER_VMID);
    g_num(a, 160, 216, 76, 24, b->total, RGB(255,230,150), 18, ALIGN_CENTER_VMID);
    static const char *const branks[4] = { "טירון", "מתקדם", "מומחה", "אלוף" };
    int rk = (b->level >= 10) ? 3 : (b->level >= 6) ? 2 : (b->level >= 3) ? 1 : 0;
    g_text(a, 160, 248, 76, 20, branks[rk], RGB(150,220,255), 14, ALIGN_CENTER_VMID);
}
const game_t game_blocks = { "בלוקים נופלים", "4/6 הזזה, 5 סיבוב, 2 הפלה מהירה, 8 למטה.",
    IC_BLOCKS, CAT_ACTION, 5, 0, RGB(15,15,25), RGB(50,60,120), bl_init, bl_key, bl_step, bl_draw };

/* ================= Brick breaker - port of cursed-breakout (MIT) ================= */
#define BR_X0 0
#define BR_Y0 58
#define BRW 24
#define BRH 12
#define PAD_Y 282
#define PAD_W 48
static void bo_layout(app_t *a) {                 /* random layout: bricks[i][j] = rand() % 2 */
    breakout_t *o = &a->u.bo; int n;
    do { n = 0; for (int i = 0; i < 6; i++) for (int j = 0; j < 10; j++) n += (o->br[i][j] = (uint8_t)g_rnd(a, 2)); } while (!n);
}
static void bo_serve(breakout_t *o) {
    o->px = (LCD_W - PAD_W) / 2; o->bx = o->px + PAD_W / 2 - 3; o->by = PAD_Y - 7;
    o->vx = -3; o->vy = -4; o->launched = 0;
}
static void bo_init(app_t *a) {
    breakout_t *o = &a->u.bo;
    o->balls = 3; o->mult = 1; o->level = 1;
    bo_layout(a); bo_serve(o);
}
static void bo_add(app_t *a, uint32_t pts) {
    breakout_t *o = &a->u.bo;
    a->score += pts; o->newball += (uint16_t)pts;
    if (o->newball >= 2000) { o->newball -= 2000; o->balls++; }           /* SCORE_TO_NEW_BALL */
}
static int bo_hit(app_t *a, int x, int y) {
    breakout_t *o = &a->u.bo;
    if (y < BR_Y0 || y >= BR_Y0 + 6 * BRH || x < 0 || x >= 240) return 0;
    int r = (y - BR_Y0) / BRH, c = (x - BR_X0) / BRW;
    if (!o->br[r][c]) return 0;
    o->br[r][c] = 0;
    bo_add(a, o->mult);
    if (o->mult < 20) o->mult++;                                        /* increaseMult() */
    return 1;
}
static void bo_step(app_t *a) {
    breakout_t *o = &a->u.bo;
    if (!o->launched) { o->bx = o->px + PAD_W / 2 - 3; return; }
    int nx = o->bx + o->vx;
    if (nx < 0 || nx > LCD_W - 6) { o->vx = (int16_t)-o->vx; nx = o->bx + o->vx; }
    if (bo_hit(a, o->vx > 0 ? nx + 5 : nx, o->by + 3)) { o->vx = (int16_t)-o->vx; nx = o->bx; }
    o->bx = (int16_t)nx;
    int ny = o->by + o->vy;
    if (ny < TOP + 2) { o->vy = (int16_t)-o->vy; ny = o->by + o->vy; }
    if (bo_hit(a, o->bx + 3, o->vy > 0 ? ny + 5 : ny)) { o->vy = (int16_t)-o->vy; ny = o->by; }
    if (o->vy > 0 && ny + 6 >= PAD_Y && o->by + 6 <= PAD_Y && o->bx + 6 > o->px && o->bx < o->px + PAD_W) {
        int off = (o->bx + 3) - (o->px + PAD_W / 2);                     /* -27..27 */
        o->vy = (int16_t)-o->vy; ny = PAD_Y - 6;
        o->vx = (int16_t)(off / 6); if (!o->vx) o->vx = off < 0 ? -1 : 1;
    }
    o->by = (int16_t)ny;
    if (o->by > BOT) {                                                   /* the death state */
        o->balls--; o->mult = 1;
        if (o->balls < 0) { o->balls = 0; g_finish(a, 0); return; }
        bo_serve(o);
    }
    int left = 0;
    for (int i = 0; i < 6; i++) for (int j = 0; j < 10; j++) left += o->br[i][j];
    if (!left) { bo_add(a, 10u * o->mult); o->level++; bo_layout(a); bo_serve(o); }   /* LEVEL COMPLETE */
}
static void bo_key(app_t *a, int k) {
    breakout_t *o = &a->u.bo; int d = g_dir(k);
    if (d == D_LEFT || k == KEY_1) o->px = (int16_t)(o->px - (k == KEY_1 ? 48 : 20));
    else if (d == D_RIGHT || k == KEY_3) o->px = (int16_t)(o->px + (k == KEY_3 ? 48 : 20));
    else if (g_is_ok(k) || d == D_UP) o->launched = 1;
    if (o->px < 0) o->px = 0;
    if (o->px > LCD_W - PAD_W) o->px = LCD_W - PAD_W;
    if (!o->launched) o->bx = o->px + PAD_W / 2 - 3;
}
static void bo_draw(app_t *a) {
    static const uint16_t rc[6] = { RGB(230,60,60), RGB(240,140,40), RGB(230,210,40), RGB(60,190,70), RGB(60,140,230), RGB(150,80,220) };
    breakout_t *o = &a->u.bo;
    for (int i = 0; i < 6; i++) for (int j = 0; j < 10; j++)
        if (o->br[i][j]) g_fill(a, BR_X0 + j * BRW + 1, BR_Y0 + i * BRH + 1, BRW - 2, BRH - 2, rc[i]);
    g_fill(a, o->px, PAD_Y, PAD_W, 6, RGB(220,220,230));
    g_fill(a, o->bx, o->by, 6, 6, C_WHITE);
    for (int i = 0; i < o->balls && i < 8; i++) g_fill(a, 230 - i * 10, 288, 6, 6, RGB(200,200,90));
    g_text(a, 4, 270, 60, 18, "x", RGB(200,200,90), 13, ALIGN_LEFT_VMID);
    g_num(a, 14, 270, 40, 18, o->mult, RGB(200,200,90), 13, ALIGN_LEFT_VMID);
    g_text(a, 120, 270, 42, 18, "שלב", C_WHITE, 13, ALIGN_RIGHT_VMID);
    g_num(a, 86, 270, 32, 18, o->level, RGB(255,230,150), 13, ALIGN_LEFT_VMID);
}
const game_t game_breakout = { "שובר לבנים", "4/6 הזזת המחבט (1/3 מהר), 5 שיגור. שבור את כל הלבנים.",
    IC_BREAKOUT, CAT_ACTION, 4, 0, RGB(10,10,30), RGB(110,40,40), bo_init, bo_key, bo_step, bo_draw };

/* ================= Space defender - port of Alien Destroyer play() (MIT) ================= */
#define AL_Y 74
#define TANK_Y 268
#define NONE (-100)
static int al_w(int t) { return 16 + t * 4; }
static void sh_init(app_t *a) {
    shooter_t *s = &a->u.sh;
    for (int i = 0; i < 10; i++) { s->ax[i] = s->bx[i] = s->by[i] = s->rx[i] = s->ry[i] = NONE; s->at[i] = -1; s->rv[i] = 1; }
    s->hp = 3; s->tank = 108;
}
static void sh_step(app_t *a) {
    shooter_t *s = &a->u.sh;
    if (s->fire) s->fire--;
    for (int i = 0; i < 10; i++)                                     /* aliens randomly shoot */
        if (s->ax[i] != NONE && s->by[i] == NONE && g_rnd(a, 5) == 0) { s->bx[i] = (int16_t)(s->ax[i] + al_w(s->at[i]) / 2); s->by[i] = AL_Y + 12; }
    if (s->acount == 0 && s->ecount == 0) {                          /* spawn next wave */
        if (s->wave < 8) s->wave++;
        for (int i = 0; i < s->wave; i++) {
            s->at[i] = (int8_t)g_rnd(a, 5);
            s->ax[i] = (int16_t)((LCD_W / (s->wave + 1)) * (i + 1) - al_w(s->at[i]) / 2);
            s->acount++;
        }
    }
    for (int i = 0; i < 10; i++) if (s->by[i] != NONE) {             /* moveAlienProjectile() */
        s->by[i] += 6;
        if (s->by[i] > TANK_Y + 16) s->by[i] = s->bx[i] = NONE;
    }
    if (++s->adelay == 4) {                                          /* moveAlien() + rocketAcceleration() */
        int last = 0, first = LCD_W;
        for (int i = 0; i < 10; i++) if (s->ax[i] != NONE) {
            s->ax[i] += s->adir ? 4 : -4;
            if (s->ax[i] + al_w(s->at[i]) > last) last = s->ax[i] + al_w(s->at[i]);
            if (s->ax[i] < first) first = s->ax[i];
        }
        if (s->adir && last >= LCD_W - 6) s->adir = 0;
        if (!s->adir && first <= 6) s->adir = 1;
        for (int i = 0; i < 10; i++) if (s->ry[i] != NONE) s->rv[i]++;
        s->adelay = 0;
    }
    for (int i = 0; i < 10; i++) if (s->ry[i] != NONE) {             /* moveRockets() */
        s->ry[i] -= (int16_t)(s->rv[i] * 4);
        if (s->ry[i] < TOP) { s->ry[i] = s->rx[i] = NONE; s->rv[i] = 1; }
    }
    for (int i = 0; i < 10; i++) if (s->ry[i] != NONE) for (int j = 0; j < 10; j++) {   /* checkCollisions() */
        if (s->ax[j] != NONE && s->ax[j] <= s->rx[i] && s->rx[i] <= s->ax[j] + al_w(s->at[j]) &&
            s->ry[i] <= AL_Y + 12 && s->ry[i] >= AL_Y - 24) {
            s->ax[j] = NONE; s->acount--; a->score += 10;
            for (int h = 0; h < 10; h++) if (!s->et[h]) { s->et[h] = 8; s->ex[h] = s->rx[i]; s->ecount++; break; }
            s->rx[i] = s->ry[i] = NONE; s->rv[i] = 1;
            break;
        }
    }
    for (int i = 0; i < 10; i++)
        if (s->by[i] != NONE && s->by[i] >= TANK_Y - 4 && s->by[i] <= TANK_Y + 10 && s->bx[i] >= s->tank - 3 && s->bx[i] <= s->tank + 27) {
            s->hp--; s->bx[i] = s->by[i] = NONE;
        }
    for (int h = 0; h < 10; h++) if (s->et[h] && --s->et[h] == 0) s->ecount--;
    if (s->hp == 0) g_finish(a, 0);
}
static void sh_key(app_t *a, int k) {
    shooter_t *s = &a->u.sh; int d = g_dir(k);
    if (d == D_RIGHT) { if (s->tank < LCD_W - 30) s->tank += 12; }       /* moveTank() */
    else if (d == D_LEFT) { if (s->tank > 6) s->tank -= 12; }
    else if ((d == D_UP || g_is_ok(k)) && !s->fire) {                    /* fireTank() */
        for (int i = 0; i < 10; i++) if (s->rx[i] == NONE) { s->rx[i] = (int16_t)(s->tank + 12); s->ry[i] = TANK_Y - 8; break; }
        s->fire = 4;
    }
}
static void sh_draw(app_t *a) {
    static const uint16_t ac[5] = { RGB(120,220,120), RGB(220,120,220), RGB(120,200,240), RGB(240,200,90), RGB(240,120,100) };
    shooter_t *s = &a->u.sh;
    for (int i = 0; i < 12; i++) g_fill(a, (int)((i * 73 + 17) % 236), 56 + (int)((i * 41) % 200), 2, 2, RGB(180,180,200));
    for (int i = 0; i < 10; i++) if (s->ax[i] != NONE) {
        int w = al_w(s->at[i]); uint16_t c = ac[s->at[i] % 5];
        g_fill(a, s->ax[i], AL_Y, w, 8, c);
        g_fill(a, s->ax[i] + 2, AL_Y + 8, 3, 4, c); g_fill(a, s->ax[i] + w - 5, AL_Y + 8, 3, 4, c);
        g_fill(a, s->ax[i] + w / 2 - 2, AL_Y - 4, 4, 4, c);
    }
    for (int i = 0; i < 10; i++) {
        if (s->by[i] != NONE) g_fill(a, s->bx[i] - 1, s->by[i], 3, 7, RGB(255,90,60));
        if (s->ry[i] != NONE) g_fill(a, s->rx[i] - 1, s->ry[i], 3, 9, RGB(255,255,140));
        if (s->et[i]) { int r = 12 - s->et[i]; g_fill(a, s->ex[i] - r, AL_Y + 4 - r / 2, r * 2, r, RGB(255,170,40)); }
    }
    g_fill(a, s->tank, TANK_Y + 6, 24, 10, RGB(90,200,120));
    g_fill(a, s->tank + 9, TANK_Y, 6, 7, RGB(90,200,120));
    g_fill(a, 0, TANK_Y + 16, LCD_W, BOT - TANK_Y - 16, RGB(110,100,90));
    g_text(a, 170, TANK_Y + 16, 60, BOT - TANK_Y - 16, "גל", C_WHITE, 12, ALIGN_RIGHT_VMID);
    g_num(a, 140, TANK_Y + 16, 28, BOT - TANK_Y - 16, s->wave, RGB(255,230,150), 12, ALIGN_LEFT_VMID);
    for (int i = 0; i < s->hp; i++) g_fill(a, 228 - i * 12, 58, 8, 8, RGB(240,70,70));
}
const game_t game_shooter = { "מגן החלל", "4/6 תזוזה, 5 או 2 ירי. פגע בחלליות והתחמק מהפצצות.",
    IC_SHOOTER, CAT_ACTION, 4, 0, RGB(5,5,25), RGB(40,60,120), sh_init, sh_key, sh_step, sh_draw };
