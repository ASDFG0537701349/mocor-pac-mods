#ifndef KIWIX_FONTS_H
#define KIWIX_FONTS_H

#include "kiwix_types.h"
#include "pal.h"

/*
 * Kiwix Visual Design System:
 * 1. Recommended Font Presets & Line Spacing for 2.4" 240x320 IPS screen
 * 2. Day / Sepia / Night Color Themes
 * 3. Crisp 10x10 Pixel Monochrome Icons (zero external asset files)
 * 4. Chamfered Cards & Sleek Scrollbars
 */

typedef enum {
    KX_THEME_DAY   = 0, /* Classic Kiwix White + Deep Cobalt */
    KX_THEME_SEPIA = 1, /* Warm Paper (reduces glare on IPS) */
    KX_THEME_NIGHT = 2  /* Dark Mode (easy on eyes / saves power) */
} kx_theme_id_t;

typedef enum {
    KX_SPACE_COMPACT     = 0, /* +2px */
    KX_SPACE_RECOMMENDED = 1, /* +4px */
    KX_SPACE_RELAXED     = 2  /* +6px */
} kx_spacing_id_t;

typedef struct {
    kx_theme_id_t id;
    const char   *label_he;
    kx_u16        bg;
    kx_u16        surface;       /* Cards & alternating rows */
    kx_u16        fg;
    kx_u16        muted;
    kx_u16        border;
    kx_u16        header_bg;
    kx_u16        header_accent; /* 2px accent strip under header */
    kx_u16        header_fg;
    kx_u16        heading_fg;
    kx_u16        heading_bar;   /* Vertical accent next to headings */
    kx_u16        link_fg;
    kx_u16        link_bg_tint;  /* Subtle highlight on lines containing links */
    kx_u16        sel_bg;        /* Active focused row/link background */
    kx_u16        sel_fg;
    kx_u16        find_bg;       /* Find-in-page match highlight */
    kx_u16        find_fg;
    kx_u16        softkey_bg;
    kx_u16        softkey_fg;
    kx_u16        badge_bg;
    kx_u16        badge_fg;
} kx_theme_palette_t;

typedef struct {
    pal_font_size_t font_size;
    const char     *name_he;
    const char     *desc_he;
    int             px_height;
    int             approx_chars_per_line;
    kx_bool         recommended;
} kx_font_profile_t;

typedef enum {
    KX_ICON_BOOK = 0,
    KX_ICON_SEARCH,
    KX_ICON_HOME,
    KX_ICON_DICE,
    KX_ICON_STAR,
    KX_ICON_FOLDER,
    KX_ICON_LINK,
    KX_ICON_TOC,
    KX_ICON_FIND,
    KX_ICON_FONT,
    KX_ICON_THEME,
    KX_ICON_SETTINGS
} kx_icon_id_t;

const kx_theme_palette_t *kx_get_theme(kx_theme_id_t id);
const kx_font_profile_t  *kx_get_font_profile(pal_font_size_t size);
const char               *kx_get_spacing_label(kx_spacing_id_t sp);
int                       kx_get_line_spacing_px(kx_spacing_id_t sp);

/* UI drawing helpers built on PAL primitives */
void kx_ui_draw_card(int x, int y, int w, int h, kx_u16 fill, kx_u16 border);
void kx_ui_draw_badge(int x, int y, int w, int h,
                      const char *text, kx_u16 bg, kx_u16 fg);
void kx_ui_draw_scrollbar(int x, int y, int h,
                          int total_items, int visible_items, int scroll_pos,
                          kx_u16 track_col, kx_u16 thumb_col);
void kx_ui_draw_icon(int x, int y, kx_icon_id_t icon, kx_u16 fg);

#endif /* KIWIX_FONTS_H */
