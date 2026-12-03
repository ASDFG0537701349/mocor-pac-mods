/* Games collection v22 - shared definitions.
 * Rules of the firmware cave: no .data/.bss (all state lives in app_t on the
 * heap), byte-safe accesses (-mno-unaligned-access), Thumb-2 code only. */
#pragma once
#include "../epub_reader_v2/mocor_api.h"
#include "assets.h"

#define APP_MAGIC    0x47414D32u          /* "GAM2" */
#define WIN_ID_GAMES 0x00330078u          /* same window id as the v16 hub */
#define LCD_W 240
#define LCD_H 320
#define STATUS_H 18
#define HDR_Y  STATUS_H                  /* header bar 18..50 */
#define TOP    50                        /* play area 50..296 */
#define BOT    296                       /* softkey bar 296..320 */

#define RGB(r,g,b) ((uint16_t)((((r)&0xF8)<<8)|(((g)&0xFC)<<3)|(((b)&0xF8)>>3)))
#define C_WHITE RGB(255,255,255)
#define C_BLACK RGB(0,0,0)

/* MMK timer (mmk_timer.c in the firmware; verified callers e.g. 0x8807F6BA):
 * id = CreateWinTimer(win, ms, is_period, 0, 0); StopTimer(id);
 * expiry is delivered to the window as MSG_TIMER (0xF020, param = &id). */
#define FN_MMK_CreateWinTimer ((uint8_t  (*)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))(0x88B4ADB5))
#define FN_MMK_StopTimer      ((uint32_t (*)(uint8_t))(0x88B4ADF3))
#define MSG_TIMER 0xF020

enum { CAT_ACTION, CAT_PUZZLE, CAT_BOARD, CAT_COUNT };
enum { SC_HOME, SC_LIST, SC_PLAY, SC_SCORES, SC_SNAKE_SET };
enum { GF_LOWER = 1, GF_WINS = 2 };      /* best = lowest value / count of wins */
enum { D_NONE = -1, D_UP = 0, D_RIGHT, D_DOWN, D_LEFT };

typedef struct app app_t;
typedef struct {
    const char *name;                    /* UTF-8 */
    const char *help;                    /* UTF-8, shown in the list */
    uint8_t icon, cat, tick, flags;      /* tick: timer period in 10 ms (0 = none) */
    uint16_t bg, bar;
    void (*init)(app_t *);
    void (*key)(app_t *, int k);         /* raw MOCOR key code */
    void (*step)(app_t *);               /* timer tick (NULL if tick == 0) */
    void (*draw)(app_t *);
} game_t;

#define N_GAMES 15
#define SAVE_MAGIC 0x53434732u           /* "2GCS" */
typedef struct {
    uint32_t magic, seq;
    uint32_t best[16];
    uint8_t  soko_level, sn_speed, sn_walls, sn_grow;
    uint32_t crc;
} save_t;

/* ---- per-game state ---- */
typedef struct { uint8_t x[256], y[256]; uint16_t len; uint8_t dir, ndir, fx, fy, wait, speed, level, grow_pend, bx, by, b_ticks, eaten; } snake_t;
typedef struct {                                   /* jserv/tetris (MIT) */
    uint8_t board[22][14];                         /* GAME_BOARD 20x12 + wall frame */
    int8_t  ox, oy; uint8_t type, orient, has, next, next_orient;
    uint8_t grounded, lock_resets;
    uint16_t level, rows, total; int16_t timeout, acc, lock_acc;
} blocks_t;
typedef struct {                                   /* cursed-breakout (MIT) */
    uint8_t br[6][10];
    int16_t px, bx, by, vx, vy;
    uint16_t mult, newball, level; int8_t balls; uint8_t launched;
} breakout_t;
typedef struct {                                   /* Alien Destroyer (MIT) */
    int16_t ax[10]; int8_t at[10];
    int16_t bx[10], by[10], rx[10], ry[10]; int8_t rv[10];
    int16_t ex[10]; uint8_t et[10];
    uint8_t adir, acount, ecount, wave, hp, fire, adelay; int16_t tank;
} shooter_t;
typedef struct {
    uint8_t b[4][4], prev[4][4], shift[4][4];
    uint8_t anim, dir;
    int8_t  queued;
} g2048_t;       /* mevdschee/2048.c (MIT) */
typedef struct {
    char m[16][20]; uint8_t w, h, px, py, lvl, nundo, boxes_left;
    uint16_t moves; uint8_t undo[64];
} soko_t;
typedef struct { uint8_t v[9][9], s[9][9], cx, cy, flags, first, stk[81]; } mines_t;
typedef struct { uint8_t g[81], sol[81], cx, cy, errs; } sudoku_t;
typedef struct { uint8_t t[16], gap; } fifteen_t;   /* sgt-puzzles fifteen.c (MIT) */
typedef struct { uint8_t g[25], cx, cy; } flip_t;   /* sgt-puzzles flip.c (MIT) */
typedef struct { uint8_t c[11][10], cx, cy, sel[11][10], nsel; } same_t; /* samegame.c (MIT) */
typedef struct {                                   /* mcu-max (MIT) */
    uint32_t mm[64];                               /* struct mcumax_state (asserted <= 256) */
    uint8_t cx, cy, from, lf, lt, state, side_over;
} chess_t;
typedef struct { uint8_t b[6][7], col, think; } c4_t;
typedef struct { uint8_t b[8][8], cx, cy, think; } reversi_t;
typedef struct { uint8_t b[8][8], cx, cy, think; int8_t sr, sc; } checkers_t;

struct app {
    uint32_t magic, win;
    void    *fb; uint32_t stride; uint8_t bpp32;
    uint8_t  screen, cat, sel, game, timer, paused, over, kick;
    uint32_t rng, score, moves;
    save_t   sv;
    uint16_t wbuf[96];
    uint16_t wpath[40];
    union {
        snake_t sn; blocks_t bl; breakout_t bo; shooter_t sh; g2048_t g2; soko_t so;
        mines_t mi; sudoku_t su; fifteen_t fi; flip_t fl; same_t sa; chess_t ch;
        c4_t c4; reversi_t rv; checkers_t ck;
    } u;
};

/* hub services */
void     g_zero(void *p, uint32_t n);
uint32_t g_rnd(app_t *a, uint32_t n);
void     g_fill(app_t *a, int x, int y, int w, int h, uint16_t c);
void     g_text(app_t *a, int x, int y, int w, int h, const char *u8, uint16_t col, uint32_t font, uint32_t align);
void     g_num(app_t *a, int x, int y, int w, int h, uint32_t v, uint16_t col, uint32_t font, uint32_t align);
void     g_icon(app_t *a, const uint16_t *bm, int x, int y, int sc, uint16_t col);
int      g_dir(int k);                   /* arrows + 2/4/6/8 -> D_*, else D_NONE */
int      g_is_ok(int k);                 /* OK or 5 */
void     g_finish(app_t *a, int won);    /* game over / won: records best, saves */
void     g_set_best(app_t *a, uint32_t v); /* for progress-type records */
void     g_save(app_t *a);
void     g_kick(app_t *a);              /* run game->step once, after 30 ms */
void     g_kick_ms(app_t *a, uint32_t ms); /* run game->step once, after ms */

/* games */
extern const game_t game_snake, game_blocks, game_breakout, game_shooter, game_2048, game_soko,
                    game_mines, game_sudoku, game_fifteen, game_flip, game_same, game_chess,
                    game_c4, game_reversi, game_checkers;
