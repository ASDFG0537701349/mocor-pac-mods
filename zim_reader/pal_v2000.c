#include "pal.h"
#include "utf8_hebrew.h"
#include "../epub_reader_v2/mocor_api.h"
#include <string.h>
#include <stdio.h>

struct pal_file_s { SFS_HANDLE handle; kx_u32 size; };

void *pal_malloc(size_t n) { return FN_SCI_ALLOCA(n ? (uint32_t)n : 1, "zim", 1); }
void *pal_calloc(size_t count, size_t size) {
    void *p;
    size_t n;
    if (size && count > (size_t)-1 / size) return NULL;
    n = count * size;
    p = pal_malloc(n);
    if (p) memset(p, 0, n);
    return p;
}
void pal_free(void *p) { if (p) FN_SCI_FREE(p, "zim", 1); }
void *pal_realloc(void *p, size_t n) {
    /* The core never calls this on the handset. A non-NULL pointer has no
       allocation-size metadata, so refusing is safer than copying past it. */
    return p ? NULL : pal_malloc(n);
}

static int path_to_wide(const char *path, uint16_t *wide) {
    return path && kx_utf8_to_utf16(path, -1, wide, KIWIX_MAX_PATH) > 0;
}
static pal_file_t *open_file(const char *path, uint32_t mode) {
    uint16_t wide[KIWIX_MAX_PATH];
    SFS_HANDLE h;
    pal_file_t *f;
    if (!path_to_wide(path, wide)) return NULL;
    h = FN_SFS_CreateFile(wide, mode, 0, 0);
    if (!h || h == (SFS_HANDLE)-1) return NULL;
    f = (pal_file_t *)pal_malloc(sizeof(*f));
    if (!f) { FN_SFS_CloseFile(h); return NULL; }
    f->handle = h;
    f->size = 0;
    if (mode == SFS_MODE_READ_EXIST && FN_SFS_GetFileSize(h, &f->size) != 0) {
        FN_SFS_CloseFile(h); pal_free(f); return NULL;
    }
    return f;
}
pal_file_t *pal_fopen_read(const char *p) { return open_file(p, SFS_MODE_READ_EXIST); }
pal_file_t *pal_fopen_write(const char *p) { return open_file(p, SFS_MODE_WRITE_CREATE); }
void pal_fclose(pal_file_t *f) { if (f) { FN_SFS_CloseFile(f->handle); pal_free(f); } }
kx_bool pal_fseek64(pal_file_t *f, kx_u64 off) {
    if (!f || off > 0xFFFFFFFFu) return KX_FALSE;
    return FN_SFS_SetFilePointer(f->handle, (int64_t)off, SFS_SEEK_BEGIN) == 0;
}
size_t pal_fread(pal_file_t *f, void *buf, size_t n) {
    uint32_t got = 0;
    if (!f || !buf || n > 0xFFFFFFFFu) return 0;
    return FN_SFS_ReadFile(f->handle, buf, (uint32_t)n, &got, NULL) == 0 ? got : 0;
}
size_t pal_fwrite(pal_file_t *f, const void *buf, size_t n) {
    uint32_t wrote = 0;
    if (!f || !buf || n > 0xFFFFFFFFu) return 0;
    return FN_SFS_WriteFile(f->handle, buf, (uint32_t)n, &wrote, NULL) == 0 ? wrote : 0;
}
kx_u64 pal_fsize64(pal_file_t *f) { return f ? f->size : 0; }
kx_bool pal_fexists(const char *path) {
    pal_file_t *f = pal_fopen_read(path);
    if (!f) return KX_FALSE;
    pal_fclose(f);
    return KX_TRUE;
}

static int ends_with_ci(const char *s, const char *suffix) {
    size_t n = strlen(s), m = strlen(suffix), i;
    if (n < m) return 0;
    for (i = 0; i < m; ++i) {
        char a = s[n - m + i], b = suffix[i];
        if (a >= 'A' && a <= 'Z') a += 'a' - 'A';
        if (b >= 'A' && b <= 'Z') b += 'a' - 'A';
        if (a != b) return 0;
    }
    return 1;
}
static void wide_to_utf8(const uint16_t *wide, char *out, size_t cap) {
    size_t n = 0;
    while (*wide && n + 4 < cap) n += kx_utf8_encode(*wide++, out + n);
    out[n] = 0;
}
int pal_scan_zim_files(const char *dir, pal_dir_entry_t *out, int max) {
    char pattern[KIWIX_MAX_PATH];
    uint16_t wide[KIWIX_MAX_PATH];
    SFS_FIND_DATA_T *fd;
    SFS_HANDLE h;
    int count = 0;
    size_t dirlen;
    if (!dir || !*dir || !out || max <= 0) return 0;
    dirlen = strlen(dir);
    if (snprintf(pattern, sizeof(pattern), "%s%s*", dir,
                 dir[dirlen - 1] == '\\' ? "" : "\\") >= (int)sizeof(pattern)) return 0;
    if (!path_to_wide(pattern, wide)) return 0;
    fd = (SFS_FIND_DATA_T *)pal_malloc(sizeof(*fd));
    if (!fd) return 0;
    h = FN_SFS_FindFirstFile(wide, fd);
    if (!h || h == (SFS_HANDLE)-1) { pal_free(fd); return 0; }
    do {
        char name[KIWIX_MAX_PATH];
        int split;
        if (fd->attr & SFS_ATTR_DIR) continue;
        wide_to_utf8(fd->name, name, sizeof(name));
        split = ends_with_ci(name, ".zimaa");
        if (!split && !ends_with_ci(name, ".zim")) continue;
        strncpy(out[count].name, name, KIWIX_MAX_PATH - 1);
        out[count].name[KIWIX_MAX_PATH - 1] = 0;
        if (snprintf(out[count].full_path, KIWIX_MAX_PATH, "%s%s%s", dir,
                     dir[dirlen - 1] == '\\' ? "" : "\\", name) >= KIWIX_MAX_PATH) continue;
        out[count].size_bytes = fd->length;
        out[count].is_split = split;
        count++;
    } while (count < max && FN_SFS_FindNextFile(h, fd) == 0);
    FN_SFS_FindClose(h);
    pal_free(fd);
    return count;
}

static int frame(void **fb, uint32_t *stride, int *bpp32) {
    uint32_t w = 0, h = 0, fmt;
    if (!FN_GUILCD_GetLayerInfo(LCD_DEV_MAIN, stride, &w, &h, fb) ||
        !*fb || w < KIWIX_SCREEN_W || h < KIWIX_SCREEN_H) return 0;
    fmt = FN_GUILCD_GetPixelFormat(LCD_DEV_MAIN);
    *bpp32 = fmt == 0 || fmt == 9;
    return 1;
}
void pal_lcd_get_size(int *w, int *h) {
    if (w) *w = KIWIX_SCREEN_W;
    if (h) *h = KIWIX_SCREEN_H;
}
void pal_lcd_fill_rect(int x, int y, int w, int h, kx_u16 color) {
    void *fb; uint32_t stride = 0; int bpp32, yy, xx;
    if (x < 0) { w += x; x = 0; }
    if (y < 18) { h -= 18 - y; y = 18; }
    if (x + w > KIWIX_SCREEN_W) w = KIWIX_SCREEN_W - x;
    if (y + h > KIWIX_SCREEN_H) h = KIWIX_SCREEN_H - y;
    if (w <= 0 || h <= 0 || !frame(&fb, &stride, &bpp32)) return;
    if (bpp32) {
        uint32_t r = (color >> 11) & 31, g = (color >> 5) & 63, b = color & 31;
        uint32_t c = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) |
                     (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
        for (yy = y; yy < y + h; yy++) {
            uint32_t *row = (uint32_t *)fb + yy * stride + x;
            for (xx = 0; xx < w; xx++) row[xx] = c;
        }
    } else {
        for (yy = y; yy < y + h; yy++) {
            uint16_t *row = (uint16_t *)fb + yy * stride + x;
            for (xx = 0; xx < w; xx++) row[xx] = color;
        }
    }
}
void pal_lcd_draw_hline(int x, int y, int w, kx_u16 c) { pal_lcd_fill_rect(x, y, w, 1, c); }
void pal_lcd_draw_vline(int x, int y, int h, kx_u16 c) { pal_lcd_fill_rect(x, y, 1, h, c); }
void pal_lcd_draw_rect_outline(int x, int y, int w, int h, kx_u16 c) {
    pal_lcd_draw_hline(x, y, w, c); pal_lcd_draw_hline(x, y + h - 1, w, c);
    pal_lcd_draw_vline(x, y, h, c); pal_lcd_draw_vline(x + w - 1, y, h, c);
}
int pal_lcd_font_height_px(pal_font_size_t size) {
    static const uint8_t heights[] = {12, 14, 16, 20, 10};
    return (unsigned)size < PAL_FONT_COUNT ? heights[size] : 14;
}
void pal_lcd_draw_text_utf8(int x, int y, int w, int h, const char *text,
                            int bytes, kx_u16 fg, kx_u16 bg,
                            pal_font_size_t size, pal_align_t align, kx_bool bold) {
    uint16_t wide[256]; int n; GUI_RECT_T rect; MMI_STRING_T ms; GUISTR_STYLE_T style;
    uint32_t al = align == PAL_ALIGN_RIGHT ? ALIGN_RIGHT_VMID :
                  align == PAL_ALIGN_CENTER ? ALIGN_CENTER_VMID : ALIGN_LEFT_VMID;
    (void)bg; (void)bold;
    if (!text || w <= 0 || h <= 0) return;
    if (y < 18) { h -= 18 - y; y = 18; }
    if (h <= 0) return;
    n = kx_utf8_to_utf16(text, bytes, wide, 256);
    if (n <= 0) return;
    rect.left = x; rect.top = y; rect.right = x + w - 1; rect.bottom = y + h - 1;
    ms.wstr_ptr = wide; ms.wstr_len = (uint16_t)n; ms.is_ucs2 = 0;
    memset(&style, 0, sizeof(style));
    FN_GUISTR_STYLE_Init(&style, al, pal_lcd_font_height_px(size), fg);
    FN_GUISTR_DrawTextInRect(LCD_DEV_MAIN, &rect, &rect, &ms, &style, GUISTR_STATE_STD, -1);
}
int pal_lcd_measure_utf8_px(const char *text, int bytes, pal_font_size_t size, kx_bool bold) {
    uint16_t wide[256]; int n;
    (void)bold;
    if (!text) return 0;
    n = kx_utf8_to_utf16(text, bytes, wide, 256);
    return n > 0 ? n * (pal_lcd_font_height_px(size) / 2 + 1) : 0;
}
void pal_lcd_flush(void) {
    GUI_RECT_T r = {0, 18, KIWIX_SCREEN_W - 1, KIWIX_SCREEN_H - 1};
    FN_GUILCD_InvalidateRect(LCD_DEV_MAIN, r);
}
kx_bool pal_native_text_input(const char *title, char *buf, size_t cap) {
    (void)title; (void)buf; (void)cap; return KX_FALSE;
}
/* Filled in by the window adapter once its periodic timer is registered. */
extern kx_u32 zim_window_ticks_ms(void);
kx_u32 pal_get_ticks_ms(void) { return zim_window_ticks_ms(); }
