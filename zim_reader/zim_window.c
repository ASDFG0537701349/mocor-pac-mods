#include "kiwix_app.h"
#include "../epub_reader_v2/mocor_api.h"

#define WIN_ID_ZIM 0x00330081u
#define ZIM_MAGIC  0x5A494D31u
#define MSG_TIMER  0xF020u
#define FN_MMK_CreateWinTimer ((uint8_t (*)(uint32_t,uint32_t,uint32_t,uint32_t,uint32_t))(0x88B4ADB5))
#define FN_MMK_StopTimer ((uint32_t (*)(uint8_t))(0x88B4ADF3))

typedef struct {
    uint32_t magic, win, ticks;
    uint8_t timer;
    kiwix_app_t *app;
} zim_window_t;

kx_u32 zim_window_ticks_ms(void) {
    zim_window_t *ctx = (zim_window_t *)FN_MMK_GetWinAddData(WIN_ID_ZIM);
    return ctx && ctx->magic == ZIM_MAGIC ? ctx->ticks : 0;
}

static pal_key_t key_from_code(uint8_t code) {
    switch (code) {
    case KEY_UP: return PAL_KEY_UP;
    case KEY_DOWN: return PAL_KEY_DOWN;
    case KEY_LEFT: return PAL_KEY_LEFT;
    case KEY_RIGHT: return PAL_KEY_RIGHT;
    case KEY_OK:
    case KEY_WEB: return PAL_KEY_OK;
    case KEY_LSK: return PAL_KEY_SOFT_LEFT;
    case KEY_RSK: return PAL_KEY_SOFT_RIGHT;
    case KEY_STAR: return PAL_KEY_STAR;
    case KEY_HASH: return PAL_KEY_HASH;
    case KEY_0: return PAL_KEY_0;
    case KEY_1: return PAL_KEY_1;
    case KEY_2: return PAL_KEY_2;
    case KEY_3: return PAL_KEY_3;
    case KEY_4: return PAL_KEY_4;
    case KEY_5: return PAL_KEY_5;
    case KEY_6: return PAL_KEY_6;
    case KEY_7: return PAL_KEY_7;
    case KEY_8: return PAL_KEY_8;
    case KEY_9: return PAL_KEY_9;
    default: return PAL_KEY_NONE;
    }
}

static uint32_t zim_proc(uint32_t win, uint32_t msg, uint32_t param) {
    zim_window_t *ctx = (zim_window_t *)FN_MMK_GetWinAddData(win);
    (void)param;
    if (!ctx || ctx->magic != ZIM_MAGIC) return 0;
    if (msg == MSG_OPEN_WINDOW) {
        ctx->win = win;
        FN_GUIWIN_SetStbState(win);
        FN_GUIWIN_SetSoftkeyDisplay(win, 2, 1);
        FN_GUIWIN_SetTitleDisplay(win, 1);
        FN_MMIDEFAULT_TurnOnBackLight();
        FN_MMIDEFAULT_AllowTurnOffBackLight(0);
        ctx->timer = FN_MMK_CreateWinTimer(win, 100, 1, 0, 0);
        if (!kiwix_app_init(ctx->app)) { FN_MMK_CloseWin(win); return 1; }
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
        return 1;
    }
    if (msg == MSG_TIMER) { ctx->ticks += 100; return 1; }
    if (msg == MSG_FULL_PAINT) {
        if (ctx->app && FN_MMK_IsFocusWin(win)) kiwix_app_render(ctx->app);
        return 1;
    }
    if (msg == MSG_GET_FOCUS) {
        FN_MMIDEFAULT_TurnOnBackLight();
        FN_MMIDEFAULT_AllowTurnOffBackLight(0);
        FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
        return 1;
    }
    if (msg == MSG_LOSE_FOCUS) { FN_MMIDEFAULT_AllowTurnOffBackLight(1); return 1; }
    if (msg == MSG_CLOSE_WINDOW) {
        if (ctx->timer) FN_MMK_StopTimer(ctx->timer);
        FN_MMIDEFAULT_AllowTurnOffBackLight(1);
        if (ctx->app) { kiwix_app_shutdown(ctx->app); pal_free(ctx->app); }
        ctx->magic = 0;
        pal_free(ctx);
        return 1;
    }
    if ((msg & 0xFB00u) == 0xFA00u) {
        pal_key_t key;
        if ((msg & 0xFFu) == KEY_RED) return 0;
        key = key_from_code((uint8_t)(msg & 0xFFu));
        if (key == PAL_KEY_NONE) return 0;
        if (!kiwix_app_handle_key(ctx->app, key, 0)) FN_MMK_CloseWin(win);
        else FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
        return 1;
    }
    return 0;
}

void ZimReader_Open(void) {
    zim_window_t *ctx = (zim_window_t *)pal_calloc(1, sizeof(*ctx));
    static const MMI_WIN_TAB_ITEM_T tab[3] = {
        { 0x0000F001u, (uint32_t)zim_proc },
        { 0x0000F002u, WIN_ID_ZIM },
        { 0x0000F030u, 0 }
    };
    if (!ctx) return;
    ctx->app = (kiwix_app_t *)pal_malloc(sizeof(kiwix_app_t));
    if (!ctx->app) { pal_free(ctx); return; }
    ctx->magic = ZIM_MAGIC;
    if (!FN_MMK_CreateWin(tab, ctx)) { pal_free(ctx->app); pal_free(ctx); }
}
