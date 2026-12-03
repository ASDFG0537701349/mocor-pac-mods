#ifndef MOCOR_API_H
#define MOCOR_API_H
/*
 * MOCOR_20A (UMS9117) firmware API table — EPUB reader v2.
 * Every address below was verified against the firmware itself:
 *   - SFS_*: identified by the function's own trace string (e.g. "SFS_CloseFileInternal")
 *   - MMK_*: identified by hundreds of native call sites with the same argument shape
 *   - SCI_ALLOCA/FREE: ARM-mode veneers -> called with an EVEN address (no Thumb bit)
 * See EPUB_WORKLOG.md for the evidence.
 */
#include <stdint.h>
#include <stddef.h>

typedef uint32_t SFS_HANDLE;
typedef uint32_t MMI_WIN_ID_T;
typedef uint32_t MMI_MESSAGE_ID_E;

typedef struct { int16_t left, top, right, bottom; } GUI_RECT_T;
typedef struct { uint16_t *wstr_ptr; uint16_t wstr_len; uint16_t is_ucs2; } MMI_STRING_T;
typedef struct { uint32_t lcd_id; uint32_t block_id; } GUI_LCD_DEV_INFO;

/* GUISTR_STYLE_T: firmware memsets 0x2C bytes; 48 gives slack */
typedef struct {
    uint32_t font;        /* +0x00 pixel size */
    uint16_t font_color;  /* +0x04 RGB565 */
    uint16_t pad1;
    uint32_t align;       /* +0x08 */
    uint32_t words[9];
} GUISTR_STYLE_T;

/* SFS_FIND_DATA_T: firmware writes exactly 0x22C bytes (copy routine 0x8856E352) */
typedef struct {
    uint8_t  pad0[0x14];
    uint16_t attr;        /* +0x14: 0x10 = directory */
    uint16_t pad1;
    uint32_t length;      /* +0x18: file size */
    uint16_t name[256];   /* +0x1C: UTF-16LE long name */
    uint8_t  short_name[16]; /* +0x21C */
} SFS_FIND_DATA_T;        /* 0x22C */

typedef struct { uint32_t msg_id; uint32_t data; } MMI_WIN_TAB_ITEM_T;

/* ---- memory (ARM veneers: even addresses!) ---- */
#define FN_SCI_ALLOCA ((void *(*)(uint32_t, const char *, uint32_t))(0x880A1D3C))
#define FN_SCI_FREE   ((void  (*)(void *, const char *, uint32_t))(0x880A1D4C))

/* ---- windows / messages ---- */
#define FN_MMK_CreateWin     ((MMI_WIN_ID_T (*)(const void *, void *))(0x88364011))
#define FN_MMK_CloseWin      ((uint32_t (*)(MMI_WIN_ID_T))(0x8836674F))
#define FN_MMK_GetWinAddData ((void *(*)(MMI_WIN_ID_T))(0x883652D9))
#define FN_MMK_PostMsg       ((uint32_t (*)(MMI_WIN_ID_T, uint32_t, void *, uint32_t))(0x8835B4F1))
#define FN_MMK_IsFocusWin    ((uint32_t (*)(MMI_WIN_ID_T))(0x88365237))

#define FN_MMIDEFAULT_TurnOnBackLight       ((void (*)(void))(0x885F449D))
#define FN_MMIDEFAULT_AllowTurnOffBackLight ((void (*)(uint32_t))(0x885F44EF))
#define FN_MMI_GetLabelTextByLang           ((uint32_t (*)(uint32_t, MMI_STRING_T *))(0x88B50CE9))
#define FN_GUIWIN_SetTitleDisplay           ((void (*)(MMI_WIN_ID_T, uint32_t))(0x88B4A60D))
#define FN_GUIWIN_SetSoftkeyDisplay         ((void (*)(MMI_WIN_ID_T, uint32_t, uint32_t))(0x88B4A611))
#define FN_GUIWIN_SetStbState               ((void (*)(MMI_WIN_ID_T))(0x88B4A671))

/* ---- LCD / text ---- */
#define FN_GUILCD_GetPixelFormat ((uint32_t (*)(const GUI_LCD_DEV_INFO *))(0x88090C19))
#define FN_GUILCD_GetLayerInfo   ((uint32_t (*)(const GUI_LCD_DEV_INFO *, uint32_t *, uint32_t *, uint32_t *, void **))(0x88B4BD2D))
#define FN_GUILCD_InvalidateRect ((void (*)(const GUI_LCD_DEV_INFO *, GUI_RECT_T))(0x882EC081))
#define FN_GUISTR_STYLE_Init     ((void (*)(GUISTR_STYLE_T *, uint32_t, uint32_t, uint16_t))(0x8833C681))
#define FN_GUISTR_DrawTextInRect ((void (*)(const GUI_LCD_DEV_INFO *, const GUI_RECT_T *, const GUI_RECT_T *, const MMI_STRING_T *, const GUISTR_STYLE_T *, uint32_t, int32_t))(0x880B6E97))
#define FN_GUISTR_LineBreak      ((uint32_t (*)(const GUISTR_STYLE_T *, const uint16_t *, uint16_t, uint32_t, uint32_t, uint16_t *, uint16_t *, uint32_t))(0x880B7203))
#define LCD_DEV_MAIN ((const GUI_LCD_DEV_INFO *)(0x88F0E68C))

/* ---- file system (SFS) ---- */
#define FN_SFS_CreateFile      ((SFS_HANDLE (*)(const uint16_t *, uint32_t, uint32_t, uint32_t))(0x885D4403))
#define FN_SFS_CloseFile       ((uint32_t (*)(SFS_HANDLE))(0x885D4E1D))
#define FN_SFS_ReadFile        ((uint32_t (*)(SFS_HANDLE, void *, uint32_t, uint32_t *, void *))(0x885D4E4F))
#define FN_SFS_WriteFile       ((uint32_t (*)(SFS_HANDLE, const void *, uint32_t, uint32_t *, void *))(0x885D4EA7))
#define FN_SFS_SetFilePointer  ((uint32_t (*)(SFS_HANDLE, int64_t, uint32_t))(0x885D4F3B))
#define FN_SFS_GetFileSize     ((uint32_t (*)(SFS_HANDLE, uint32_t *))(0x885D5007))
#define FN_SFS_DeleteFile      ((uint32_t (*)(const uint16_t *, void *))(0x885D4697))
#define FN_SFS_CreateDirectory ((uint32_t (*)(const uint16_t *, void *))(0x885D45B5))
#define FN_SFS_FindFirstFile   ((SFS_HANDLE (*)(const uint16_t *, SFS_FIND_DATA_T *))(0x885D5041))
#define FN_SFS_FindNextFile    ((uint32_t (*)(SFS_HANDLE, SFS_FIND_DATA_T *))(0x885D5341))
#define FN_SFS_FindClose       ((uint32_t (*)(SFS_HANDLE))(0x885D537F))

#define SFS_MODE_READ_EXIST    0x31  /* READ | OPEN_EXISTING (native usage) */
#define SFS_MODE_WRITE_CREATE  0x22  /* WRITE | CREATE_ALWAYS */
#define SFS_SEEK_BEGIN         0
#define SFS_ATTR_DIR           0x10

/* ---- messages ---- */
#define MSG_OPEN_WINDOW   0xF021
#define MSG_CLOSE_WINDOW  0xF022
#define MSG_LOSE_FOCUS    0xF023
#define MSG_FULL_PAINT    0xF024
#define MSG_GET_FOCUS     0xF025

#define KEY_UP     0x01
#define KEY_DOWN   0x02
#define KEY_LEFT   0x03
#define KEY_RIGHT  0x04
#define KEY_LSK    0x05
#define KEY_0      0x07
#define KEY_1      0x08
#define KEY_2      0x09
#define KEY_3      0x0A
#define KEY_4      0x0B
#define KEY_5      0x0C
#define KEY_6      0x0D
#define KEY_7      0x0E
#define KEY_8      0x0F
#define KEY_9      0x10
#define KEY_STAR   0x11
#define KEY_HASH   0x12
#define KEY_OK     0x16
#define KEY_RSK    0x17
#define KEY_RED    0x18
#define KEY_WEB    0x1B   /* Center square key (SCI_VK_WEB) */

#define ALIGN_LEFT_VMID   6
#define ALIGN_RIGHT_VMID  7
#define ALIGN_CENTER_VMID 8
#define GUISTR_STATE_STD       0x19
#define GUISTR_STATE_WORDBREAK 0x08

static inline void *os_alloc(uint32_t sz) { return FN_SCI_ALLOCA(sz, "epub", 1); }
static inline void  os_free(void *p)      { if (p) FN_SCI_FREE(p, "epub", 1); }

#endif
