#ifndef PAL_H
#define PAL_H

#include "kiwix_types.h"
#include "kiwix_config.h"

/*
 * Platform Abstraction Layer (PAL)
 * Isolates Mocor RTOS / SFS / MMK / GUISTR from pure-C ZIM & UI logic.
 */

typedef struct pal_file_s pal_file_t;

typedef enum {
    PAL_KEY_NONE = 0,
    PAL_KEY_UP,
    PAL_KEY_DOWN,
    PAL_KEY_LEFT,
    PAL_KEY_RIGHT,
    PAL_KEY_OK,
    PAL_KEY_SOFT_LEFT,
    PAL_KEY_SOFT_RIGHT,
    PAL_KEY_BACK,
    PAL_KEY_STAR,
    PAL_KEY_HASH,
    PAL_KEY_0,
    PAL_KEY_1,
    PAL_KEY_2,
    PAL_KEY_3,
    PAL_KEY_4,
    PAL_KEY_5,
    PAL_KEY_6,
    PAL_KEY_7,
    PAL_KEY_8,
    PAL_KEY_9,
    PAL_KEY_CHAR /* Direct keyboard char on PC simulator */
} pal_key_t;

/* Four recommended font presets calibrated for 2.4" 240x320 IPS screen */
typedef enum {
    PAL_FONT_COMPACT     = 0, /* 12px - dense info & lists */
    PAL_FONT_RECOMMENDED = 1, /* 14px - optimal default balance for V2000 */
    PAL_FONT_COMFORTABLE = 2, /* 16px - comfortable reading */
    PAL_FONT_LARGE       = 3, /* 20px - large accessibility text */
    PAL_FONT_TINY = 4, /* appended to preserve saved settings */
    PAL_FONT_COUNT
} pal_font_size_t;

typedef enum {
    PAL_ALIGN_LEFT = 0,
    PAL_ALIGN_CENTER = 1,
    PAL_ALIGN_RIGHT = 2
} pal_align_t;

typedef struct {
    char name[KIWIX_MAX_PATH];
    char full_path[KIWIX_MAX_PATH];
    kx_u64 size_bytes;
    kx_bool is_split;
} pal_dir_entry_t;

/* Memory management */
void *pal_malloc(size_t size);
void *pal_calloc(size_t nmemb, size_t size);
void *pal_realloc(void *ptr, size_t new_size);
void  pal_free(void *ptr);

/* File I/O with 64-bit offsets */
pal_file_t *pal_fopen_read(const char *path);
pal_file_t *pal_fopen_write(const char *path);
void        pal_fclose(pal_file_t *f);
kx_bool     pal_fseek64(pal_file_t *f, kx_u64 offset);
size_t      pal_fread(pal_file_t *f, void *buf, size_t bytes);
size_t      pal_fwrite(pal_file_t *f, const void *buf, size_t bytes);
kx_u64      pal_fsize64(pal_file_t *f);
kx_bool     pal_fexists(const char *path);

/* Scan directory for .zim and .zimaa files */
int pal_scan_zim_files(const char *dir_path,
                       pal_dir_entry_t *out_entries,
                       int max_entries);

/* RGB565 color helper for 16-bit LCD on feature phones */
#define PAL_RGB565(r, g, b) \
    ((kx_u16)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | (((b) & 0xF8) >> 3)))

#define PAL_COLOR_WHITE      PAL_RGB565(255, 255, 255)
#define PAL_COLOR_BLACK      PAL_RGB565(0, 0, 0)
#define PAL_COLOR_HEADER_BG  PAL_RGB565(24, 72, 136)
#define PAL_COLOR_HEADER_FG  PAL_RGB565(255, 255, 255)
#define PAL_COLOR_LINK       PAL_RGB565(12, 84, 180)
#define PAL_COLOR_LINK_SEL   PAL_RGB565(255, 255, 255)
#define PAL_COLOR_LINK_BG    PAL_RGB565(24, 96, 192)
#define PAL_COLOR_MUTED      PAL_RGB565(100, 108, 120)
#define PAL_COLOR_BORDER     PAL_RGB565(196, 204, 216)
#define PAL_COLOR_ROW_ALT    PAL_RGB565(240, 244, 250)
#define PAL_COLOR_SOFTKEY_BG PAL_RGB565(230, 234, 242)
#define PAL_COLOR_HEADING    PAL_RGB565(16, 48, 96)

/* Display primitives */
void pal_lcd_get_size(int *out_w, int *out_h);
void pal_lcd_fill_rect(int x, int y, int w, int h, kx_u16 rgb565);
void pal_lcd_draw_hline(int x, int y, int w, kx_u16 rgb565);
void pal_lcd_draw_vline(int x, int y, int h, kx_u16 rgb565);
void pal_lcd_draw_rect_outline(int x, int y, int w, int h, kx_u16 rgb565);
void pal_lcd_draw_text_utf8(int x, int y, int w, int h,
                            const char *utf8_text,
                            int byte_len,
                            kx_u16 fg_rgb565,
                            kx_u16 bg_rgb565,
                            pal_font_size_t font_size,
                            pal_align_t align,
                            kx_bool bold);
int  pal_lcd_measure_utf8_px(const char *utf8_text,
                             int byte_len,
                             pal_font_size_t font_size,
                             kx_bool bold);
int  pal_lcd_font_height_px(pal_font_size_t font_size);
void pal_lcd_flush(void);

/* Native platform prompt (optional: returns KX_FALSE -> built-in T9) */
kx_bool pal_native_text_input(const char *prompt_title_utf8,
                              char *inout_utf8,
                              size_t max_bytes);

kx_u32 pal_get_ticks_ms(void);

#endif /* PAL_H */
