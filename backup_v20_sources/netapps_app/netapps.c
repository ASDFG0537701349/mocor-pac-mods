/*
 * netapps: native web browser launcher + mobile-data switch (UMS9117 / MOCOR_20A W20.46.4).
 *
 * Both features use code that already exists in this firmware; nothing is reimplemented:
 *
 *  - Browser: the Dorado WAP/HTML browser is compiled in and registered at boot
 *    (interface table 0x88423014, Entry slot 0x88678D0B).  Entry(param) with
 *    param->type (+0x08) == 0 opens the start page, or refocuses the browser main
 *    window 0x50001 if it is already open.  Entry does its own permission check
 *    (USB-disk/call state alert), SIM/flight-mode check and PDP connection.
 *
 *  - Mobile data: MMIAPICONNECTION_GetGPRSSwitchStatus (0x88B2EAE6) reads MMI NV
 *    item 0xB; 0 = ON, anything else = OFF.  MMIAPICONNECTION_SetGPRSSwitchStatus
 *    (0x88B2ED04) writes NV, updates s_gprs_turned_off and performs the GPRS
 *    attach / detach itself.  The settings label is rebuilt from NV on every
 *    paint, so it also reflects changes made anywhere else in the system.
 *
 * No .data/.bss: the cave lives in the firmware image.
 */
#include "..\epub_reader_v2\mocor_api.h"

#define FN_GPRS_GetSwitch   ((uint32_t (*)(void))0x88B2EAE7u)
#define FN_GPRS_SetSwitch   ((uint32_t (*)(uint32_t))0x88B2ED05u)
#define FN_BROWSER_Entry    ((uint32_t (*)(void *))0x88678D0Bu)
#define FN_MMK_GetFocusWin  ((uint32_t (*)(void))0x88365209u)
#define FN_MMISET_GetLang   ((uint32_t (*)(void))0x883665BFu)

#define GPRS_SWITCH_ON   0u
#define GPRS_SWITCH_OFF  1u
#define LANG_HEBREW      18u      /* index of Hebrew in this build's MMIRes text tables */

/* Entry() reads up to +0x21; 64 bytes leaves generous slack. */
#define BROWSER_PARAM_WORDS 16
#define BROWSER_TYPE_START  0u    /* +0x08: open start page / refocus main window */

void NetBrowser_Open(void) {
    volatile uint32_t p[BROWSER_PARAM_WORDS];
    for (int i = 0; i < BROWSER_PARAM_WORDS; i++) p[i] = 0;
    p[2] = BROWSER_TYPE_START;
    (void)FN_BROWSER_Entry((void *)p);
}

static int data_is_on(void) {
    return FN_GPRS_GetSwitch() == GPRS_SWITCH_ON;
}

void NetData_Toggle(void) {
    (void)FN_GPRS_SetSwitch(data_is_on() ? GPRS_SWITCH_OFF : GPRS_SWITCH_ON);
    /* repaint the settings list so the label shows the new state at once */
    uint32_t win = FN_MMK_GetFocusWin();
    if (win) (void)FN_MMK_PostMsg(win, MSG_FULL_PAINT, NULL, 0);
}

static void set_label(MMI_STRING_T *out, const uint16_t *s, uint16_t len) {
    if (!out) return;
    out->wstr_ptr = (uint16_t *)s;
    out->wstr_len = len;
    out->is_ucs2  = 0;
}

/* נתונים ניידים: פועל / כבוי */
static const uint16_t he_on[]  = { 0x05E0,0x05EA,0x05D5,0x05E0,0x05D9,0x05DD,' ',
                                   0x05E0,0x05D9,0x05D9,0x05D3,0x05D9,0x05DD,':',' ',
                                   0x05E4,0x05D5,0x05E2,0x05DC };
static const uint16_t he_off[] = { 0x05E0,0x05EA,0x05D5,0x05E0,0x05D9,0x05DD,' ',
                                   0x05E0,0x05D9,0x05D9,0x05D3,0x05D9,0x05DD,':',' ',
                                   0x05DB,0x05D1,0x05D5,0x05D9 };
static const uint16_t en_on[]  = { 'M','o','b','i','l','e',' ','d','a','t','a',':',' ','O','n' };
static const uint16_t en_off[] = { 'M','o','b','i','l','e',' ','d','a','t','a',':',' ','O','f','f' };

#define N(a) ((uint16_t)(sizeof(a) / sizeof((a)[0])))

void DataLabel_Fill(MMI_STRING_T *out) {
    int on = data_is_on();
    if (FN_MMISET_GetLang() == LANG_HEBREW) {
        if (on) set_label(out, he_on, N(he_on)); else set_label(out, he_off, N(he_off));
    } else {
        if (on) set_label(out, en_on, N(en_on)); else set_label(out, en_off, N(en_off));
    }
}

/* main-menu entry: דפדפן */
void BrowserLabel_Fill(MMI_STRING_T *out) {
    static const uint16_t w[] = { 0x05D3, 0x05E4, 0x05D3, 0x05E4, 0x05DF };
    set_label(out, w, N(w));
}
