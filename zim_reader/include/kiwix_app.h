#ifndef KIWIX_APP_H
#define KIWIX_APP_H

#include "kiwix_types.h"
#include "kiwix_config.h"
#include "pal.h"
#include "kiwix_fonts.h"
#include "zim_reader.h"
#include "html_text.h"
#include "utf8_hebrew.h"

typedef enum {
    KX_SCR_FILE_LIST = 0,
    KX_SCR_HOME,
    KX_SCR_SEARCH,
    KX_SCR_READER,
    KX_SCR_FIND_IN_PAGE,
    KX_SCR_LINKS,
    KX_SCR_TOC,
    KX_SCR_BOOKMARKS,
    KX_SCR_MENU,
    KX_SCR_SETTINGS,
    KX_SCR_MESSAGE
} kx_screen_t;

typedef struct {
    kx_u32 entry_idx;
    int    scroll_line;
    int    cursor_line;
} kx_history_item_t;

typedef struct {
    kx_u32 entry_idx;
    char   title[KIWIX_MAX_TITLE];
} kx_bookmark_t;

typedef struct {
    kx_screen_t        screen;
    kx_screen_t        prev_screen;

    zim_file_t         zim;
    html_doc_t         doc;
    char              *raw_html_buf;

    pal_dir_entry_t    files[KIWIX_MAX_ARCHIVE_FILES];
    int                file_count;
    int                file_sel;

    int                home_sel;

    /* Global article search */
    kx_keypad_input_t  search_input;
    zim_search_hit_t   hits[KIWIX_SEARCH_MAX_RESULTS];
    int                hit_count;
    int                hit_sel;
    kx_bool            deep_search_mode;
    kx_u32             deep_scan_cursor;
    char               recent_searches[KIWIX_RECENT_SEARCHES][64];
    int                recent_count;

    /* Active article reader */
    zim_dirent_t       cur_ent;
    kx_bool            has_article;
    kx_bool            article_truncated;
    int                scroll_line;
    int                cursor_line;
    int                focused_link_idx; /* Index into doc.links[], or -1 */

    /* Find inside current article */
    kx_keypad_input_t  find_input;
    html_find_hit_t    find_hits[KIWIX_FIND_MAX_HITS];
    int                find_count;
    int                find_cur;
    kx_bool            find_banner_active;

    /* Display & recommended font settings */
    pal_font_size_t    font_size;
    kx_spacing_id_t    line_spacing;
    kx_theme_id_t      theme_id;
    int                settings_sel;

    /* Back & Forward stacks */
    kx_history_item_t  back_stack[KIWIX_HISTORY_MAX];
    int                back_len;
    kx_history_item_t  fwd_stack[KIWIX_HISTORY_MAX];
    int                fwd_len;

    int                links_sel;
    int                toc_sel;

    kx_bookmark_t      bookmarks[KIWIX_BOOKMARKS_MAX];
    int                bookmark_count;
    int                bookmark_sel;

    int                menu_sel;

    char               msg_title[64];
    char               msg_body[192];
} kiwix_app_t;

kx_bool kiwix_app_init(kiwix_app_t *app);
void    kiwix_app_shutdown(kiwix_app_t *app);
void    kiwix_app_scan_files(kiwix_app_t *app);
void    kiwix_app_render(kiwix_app_t *app);
kx_bool kiwix_app_handle_key(kiwix_app_t *app, pal_key_t key, char ch);

#endif /* KIWIX_APP_H */
