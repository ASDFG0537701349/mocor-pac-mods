/* Chess vs. the phone - engine: mcu-max (MIT, Gissio; based on micro-Max by H.G. Muller). */
#define ASSET_PIECES
#include "games.h"
#include "mcumax_port.h"

#define MM(a) ((struct mcumax_state *)(void *)(a)->u.ch.mm)
#define NO_SQ 0x80
#define ENGINE_NODES 6000u
#define ENGINE_DEPTH 4u
enum { CS_PLAY = 0, CS_THINK, CS_CHECK };

static void ch_init(app_t *a) {
    chess_t *c = &a->u.ch;
    mcumax_init(MM(a));
    c->cx = 4; c->cy = 6; c->from = c->lf = c->lt = NO_SQ; c->state = CS_PLAY;
}
/* after a move: is the side to move mated / stalemated? returns 1 if the game ended */
static int ch_check_end(app_t *a, int engine_moved) {
    mcumax_game_state st = mcumax_get_game_state(MM(a));
    a->u.ch.state = (st == MCUMAX_GAME_CHECK) ? CS_CHECK : CS_PLAY;
    if (st == MCUMAX_GAME_CHECKMATE) { g_finish(a, !engine_moved); return 1; }
    if (st == MCUMAX_GAME_STALEMATE) { g_finish(a, 0); return 1; }
    return 0;
}
static void ch_key(app_t *a, int k) {
    chess_t *c = &a->u.ch; int d = g_dir(k);
    if (c->state == CS_THINK) return;
    if (d == D_UP && c->cy) c->cy--; else if (d == D_DOWN && c->cy < 7) c->cy++;
    else if (d == D_LEFT && c->cx) c->cx--; else if (d == D_RIGHT && c->cx < 7) c->cx++;
    else if (g_is_ok(k)) {
        uint8_t sq = (uint8_t)((c->cy << 4) | c->cx);
        mcumax_piece p = mcumax_get_piece(MM(a), sq);
        if (p != MCUMAX_EMPTY && !(p & MCUMAX_BLACK)) { c->from = sq; return; }   /* (re)select own piece */
        if (c->from == NO_SQ) return;
        mcumax_move mv = { c->from, sq };
        if (!mcumax_play_move(MM(a), mv)) { c->from = NO_SQ; return; }           /* illegal: engine refused */
        c->lf = c->from; c->lt = sq; c->from = NO_SQ; a->score++;
        if (ch_check_end(a, 0)) return;
        c->state = CS_THINK;
        g_kick_ms(a, 700);                           /* comfortable 700 ms AI reply delay */
    } else if (k == KEY_0) c->from = NO_SQ;
}
static void ch_step(app_t *a) {
    chess_t *c = &a->u.ch;
    if (c->state != CS_THINK) return;
    mcumax_move mv = mcumax_search_best_move(MM(a), ENGINE_NODES, ENGINE_DEPTH);
    if (mv.from == MCUMAX_SQUARE_INVALID || !mcumax_play_move(MM(a), mv)) { c->state = CS_PLAY; g_finish(a, 1); return; }
    c->lf = mv.from; c->lt = mv.to;
    ch_check_end(a, 1);
}
static void ch_draw(app_t *a) {
    chess_t *c = &a->u.ch;
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) {
        uint8_t sq = (uint8_t)((y << 4) | x); int px = 8 + x * 28, py = 52 + y * 28;
        uint16_t bg = ((x + y) & 1) ? RGB(181,136,99) : RGB(240,217,181);
        if (sq == c->lf || sq == c->lt) bg = ((x + y) & 1) ? RGB(170,162,58) : RGB(205,210,106);
        if (sq == c->from) bg = RGB(110,190,110);
        g_fill(a, px, py, 28, 28, bg);
        if (x == c->cx && y == c->cy) { g_fill(a, px, py, 28, 3, RGB(220,40,40)); g_fill(a, px, py + 25, 28, 3, RGB(220,40,40));
                                        g_fill(a, px, py, 3, 28, RGB(220,40,40)); g_fill(a, px + 25, py, 3, 28, RGB(220,40,40)); }
        mcumax_piece p = mcumax_get_piece(MM(a), sq);
        int t = MCUMAX_PIECE_TYPE(p);
        if (t < 1 || t > 6) continue;
        if (p & MCUMAX_BLACK) g_icon(a, g_pieces[t - 1], px + 2, py + 2, 2, RGB(25,25,25));
        else { g_icon(a, g_pieces[t - 1], px + 3, py + 3, 2, RGB(40,40,40)); g_icon(a, g_pieces[t - 1], px + 2, py + 2, 2, C_WHITE); }
    }
    g_text(a, 4, 276, 232, 20, c->state == CS_THINK ? "הטלפון חושב..." : c->state == CS_CHECK ? "שח! תורך (לבן)" : "תורך (לבן): אישור בחר/הזז",
           C_WHITE, 12, ALIGN_CENTER_VMID);
}
const game_t game_chess = { "שחמט", "אתה הלבן נגד הטלפון. חצים לסמן, 5 לבחור כלי ו-5 ביעד. 0 ביטול בחירה.",
    IC_CHESS, CAT_BOARD, 0, GF_WINS, RGB(60,45,35), RGB(90,60,40), ch_init, ch_key, ch_step, ch_draw };
