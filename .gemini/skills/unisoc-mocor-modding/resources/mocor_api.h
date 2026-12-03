#ifndef MOCOR_API_H
#define MOCOR_API_H

#include <stdint.h>
#include <stddef.h>

/* Basic Mocor types */
typedef uint16_t wchar_t_m;
typedef uint32_t SFS_HANDLE;
typedef uint32_t MMI_WIN_ID_T;
typedef uint32_t MMI_MESSAGE_ID_E;

typedef struct {
    int16_t left;
    int16_t top;
    int16_t right;
    int16_t bottom;
} GUI_RECT_T;

typedef struct {
    uint16_t *wstr_ptr;
    uint16_t  wstr_len;
    uint16_t  is_ucs2;
} MMI_STRING_T;

typedef struct {
    uint32_t lcd_id;
    uint32_t block_id;
} GUI_LCD_DEV_INFO;

/* GUISTR_STYLE_T is 48 bytes (12 uint32s) */
typedef struct {
    uint32_t font;         /* +0x00 */
    uint16_t font_color;   /* +0x04 */
    uint16_t pad1;
    uint32_t align;        /* +0x08 */
    uint32_t words[9];     /* +0x0C..0x2F */
} GUISTR_STYLE_T;

/* SFS_FIND_DATA_T (572 bytes = 0x23c) */
typedef struct {
    uint8_t  pad0[0x14];
    uint16_t attr;         /* +0x14: 0x10 = directory */
    uint8_t  pad1[6];
    uint16_t name[272];    /* +0x1C: UTF-16LE filename */
} SFS_FIND_DATA_T;

/* Window Table entry */
typedef struct {
    uint32_t msg_id;
    uint32_t data;
} MMI_WIN_TAB_ITEM_T;

/* Verified Firmware Addresses (TEST_6_public_vaada_plus_holybooks_final.pac) */
#define FN_SCI_ALLOCA        ((void* (*)(uint32_t size, const char *file, uint32_t line))(0x880A1D3C)) /* ARM-mode veneer: NO Thumb bit! */
#define FN_SCI_FREE          ((void (*)(void *ptr, const char *file, uint32_t line))(0x880A1D4C)) /* ARM-mode veneer: NO Thumb bit! */

#define FN_MMK_CreateWin     ((MMI_WIN_ID_T (*)(const void *win_tab, void *add_data))(0x88364011))
#define FN_MMK_CloseWin      ((uint32_t (*)(MMI_WIN_ID_T win_id))(0x8836674F))
#define FN_MMK_GetWinAddData ((void* (*)(MMI_WIN_ID_T win_id))(0x883652D9))
#define FN_MMK_SendMsg       ((uint32_t (*)(MMI_WIN_ID_T win_id, uint32_t msg_id, void *param))(0x88365EE9))

#define FN_MMIDEFAULT_TurnOnBackLight       ((void (*)(void))(0x885F449D))
#define FN_MMIDEFAULT_AllowTurnOffBackLight ((void (*)(uint32_t allow))(0x885F44EF))
#define FN_MMI_GetLabelTextByLang           ((uint32_t (*)(uint32_t label_id, MMI_STRING_T *str))(0x88B50CE9))

/* Window display helpers (take MMI_WIN_ID_T r0!) */
#define FN_GUIWIN_SetTitleDisplay           ((void (*)(MMI_WIN_ID_T win_id, uint32_t state))(0x88B4A60D))
#define FN_GUIWIN_SetSoftkeyDisplay         ((void (*)(MMI_WIN_ID_T win_id, uint32_t a, uint32_t b))(0x88B4A611))
#define FN_GUIWIN_SetStbState               ((void (*)(MMI_WIN_ID_T win_id))(0x88B4A671))

#define FN_GUILCD_GetPixelFormat ((uint32_t (*)(const GUI_LCD_DEV_INFO *dev))(0x88090C19))
#define FN_GUILCD_GetLayerInfo   ((uint32_t (*)(const GUI_LCD_DEV_INFO *dev, uint32_t *stride, uint32_t *w, uint32_t *h, void **fb))(0x88B4BD2D))
#define FN_GUILCD_InvalidateRect ((void (*)(const GUI_LCD_DEV_INFO *dev, GUI_RECT_T rect))(0x882EC081))

#define FN_GUISTR_STYLE_Init     ((void (*)(GUISTR_STYLE_T *style, uint32_t align, uint32_t font, uint16_t color))(0x8833C681))
#define FN_GUISTR_DrawTextInRect ((void (*)(const GUI_LCD_DEV_INFO *dev, const GUI_RECT_T *disp, const GUI_RECT_T *clip, const MMI_STRING_T *str, const GUISTR_STYLE_T *style, uint32_t state, int32_t dir))(0x880B6E97))
#define FN_GUISTR_LineBreak      ((uint32_t (*)(const GUISTR_STYLE_T *style, const uint16_t *wstr, uint16_t len, uint32_t state, uint32_t max_px, uint16_t *out_chars, uint16_t *out_px, uint32_t word_wrap_flag))(0x880B7203))

#define FN_SFS_CreateFile    ((SFS_HANDLE (*)(const uint16_t *path, uint32_t access, uint32_t share, uint32_t attr))(0x885D4403))
#define FN_SFS_CloseFile     ((uint32_t (*)(SFS_HANDLE h))(0x885D45B5))
#define FN_SFS_GetFileSize   ((uint32_t (*)(SFS_HANDLE h, uint32_t *size))(0x885D4E1D))
#define FN_SFS_ReadFile      ((uint32_t (*)(SFS_HANDLE h, void *buf, uint32_t to_read, uint32_t *read, void *ovl))(0x885D4E4F))
#define FN_SFS_WriteFile     ((uint32_t (*)(SFS_HANDLE h, const void *buf, uint32_t to_write, uint32_t *written, void *ovl))(0x885D4EA7))
#define FN_SFS_SetFilePointer ((uint32_t (*)(SFS_HANDLE h, int64_t offset, uint32_t origin))(0x885D4F3B))
#define FN_SFS_DeleteFile    ((uint32_t (*)(const uint16_t *path, void *ovl))(0x885D4697))
#define FN_SFS_FindFirstFile ((SFS_HANDLE (*)(const uint16_t *pattern, SFS_FIND_DATA_T *fd))(0x885D5041))
#define FN_SFS_FindNextFile  ((uint32_t (*)(SFS_HANDLE h, SFS_FIND_DATA_T *fd))(0x885D5341))
#define FN_SFS_FindClose     ((uint32_t (*)(SFS_HANDLE h))(0x885D537F))

#define LCD_DEV_MAIN ((const GUI_LCD_DEV_INFO *)(0x88F0E68C))

/* SFS flags */
#define SFS_MODE_READ_EXIST    0x31
#define SFS_MODE_WRITE_CREATE  0x22
#define SFS_SEEK_BEGIN         0
#define SFS_ATTR_DIR           0x10

/* Mocor Window Messages */
#define MSG_OPEN_WINDOW        0xF021
#define MSG_CLOSE_WINDOW       0xF022
#define MSG_LOSE_FOCUS         0xF023
#define MSG_FULL_PAINT         0xF024
#define MSG_GET_FOCUS          0xF025

/* Key Messages: (msg & 0xFB00) == 0xFA00 => 0xFA00=down, 0xFE00=repeat/long */
#define MSG_KEY_MASK           0xFF00
#define MSG_KEY_DOWN_BASE      0xFA00
#define MSG_KEY_LONG_BASE      0xFE00

#define KEY_UP                 0x01
#define KEY_DOWN               0x02
#define KEY_LEFT               0x03
#define KEY_RIGHT              0x04
#define KEY_LSK                0x05   /* Left softkey (Options/Menu) */
#define KEY_0                  0x07
#define KEY_1                  0x08
#define KEY_2                  0x09
#define KEY_3                  0x0A
#define KEY_4                  0x0B
#define KEY_5                  0x0C
#define KEY_6                  0x0D
#define KEY_7                  0x0E
#define KEY_8                  0x0F
#define KEY_9                  0x10
#define KEY_STAR               0x11
#define KEY_HASH               0x12
#define KEY_OK                 0x16   /* Center OK */
#define KEY_RSK                0x17   /* Right softkey (Back) */
#define KEY_RED                0x18   /* Hangup / Exit */
#define KEY_WEB                0x1B

/* GUISTR align & state */
#define ALIGN_LEFT_TOP         0
#define ALIGN_RIGHT_TOP        1
#define ALIGN_LEFT_VMID        6
#define ALIGN_RIGHT_VMID       7
#define ALIGN_CENTER_VMID      8

#define GUISTR_STATE_NONE      0x00
#define GUISTR_STATE_ALIGN     0x01
#define GUISTR_STATE_WORDBREAK 0x08
#define GUISTR_STATE_SINGLE    0x10
#define GUISTR_STATE_STD       0x19

/* Helpers */
static inline void *os_alloc(uint32_t sz) {
    return FN_SCI_ALLOCA(sz, "epub", 1);
}
static inline void os_free(void *p) {
    if (p) FN_SCI_FREE(p, "epub", 1);
}

#endif
