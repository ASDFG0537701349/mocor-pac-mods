/* Compiled with -S by verify_v22.py to learn app_t field offsets for the emulator tests. */
#include <stddef.h>
#include "games.h"
#define O(name, field) const unsigned off_##name = offsetof(app_t, field);
O(screen, screen) O(cat, cat) O(sel, sel) O(game, game) O(timer, timer) O(paused, paused) O(over, over)
O(kick, kick) O(score, score) O(best, sv.best) O(soko_level, sv.soko_level) O(u, u)
O(sn_x, u.sn.x) O(sn_y, u.sn.y) O(sn_len, u.sn.len) O(sn_fx, u.sn.fx) O(sn_fy, u.sn.fy) O(sn_dir, u.sn.dir)
O(bl_board, u.bl.board) O(bl_has, u.bl.has) O(bl_oy, u.bl.oy) O(bl_total, u.bl.total)
O(bo_br, u.bo.br) O(bo_balls, u.bo.balls) O(bo_by, u.bo.by) O(bo_launched, u.bo.launched)
O(sh_hp, u.sh.hp) O(sh_acount, u.sh.acount) O(sh_wave, u.sh.wave)
O(g2_b, u.g2.b) O(so_lvl, u.so.lvl) O(so_px, u.so.px) O(so_py, u.so.py) O(so_boxes, u.so.boxes_left) O(so_m, u.so.m)
O(mi_v, u.mi.v) O(mi_s, u.mi.s) O(mi_cx, u.mi.cx) O(mi_cy, u.mi.cy)
O(su_g, u.su.g) O(su_sol, u.su.sol) O(su_cx, u.su.cx) O(su_cy, u.su.cy)
O(fi_t, u.fi.t) O(fi_gap, u.fi.gap) O(fl_g, u.fl.g) O(fl_cx, u.fl.cx) O(sa_c, u.sa.c)
O(ch_mm, u.ch.mm) O(ch_state, u.ch.state) O(ch_lf, u.ch.lf) O(ch_lt, u.ch.lt)
const unsigned size_app = sizeof(app_t);
