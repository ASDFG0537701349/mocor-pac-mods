#include "kiwix_app.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static void format_size_str(kx_u64 bytes, char *out, size_t cap)
{
    if (bytes >= (kx_u64)1024 * 1024 * 1024) {
        kx_u64 tenths = (bytes * 10u) / ((kx_u64)1024 * 1024 * 1024);
        snprintf(out, cap, "%u.%u GB", (unsigned)(tenths / 10), (unsigned)(tenths % 10));
    } else if (bytes >= 1024u * 1024u) {
        snprintf(out, cap, "%u MB", (unsigned)(bytes / (1024u * 1024u)));
    } else {
        snprintf(out, cap, "%u KB", (unsigned)(bytes / 1024u));
    }
}

static void show_message(kiwix_app_t *app, kx_screen_t return_to,
                         const char *title, const char *body)
{
    app->prev_screen = return_to;
    app->screen = KX_SCR_MESSAGE;
    strncpy(app->msg_title, title ? title : "", sizeof(app->msg_title) - 1);
    app->msg_title[sizeof(app->msg_title) - 1] = '\0';
    strncpy(app->msg_body, body ? body : "", sizeof(app->msg_body) - 1);
    app->msg_body[sizeof(app->msg_body) - 1] = '\0';
}

static void load_config(kiwix_app_t *app)
{
    pal_file_t *fp;
    char buf[128];
    size_t got;
    int fs = (int)PAL_FONT_RECOMMENDED;
    int sp = (int)KX_SPACE_RECOMMENDED;
    int th = (int)KX_THEME_DAY;

    app->font_size = PAL_FONT_RECOMMENDED;
    app->line_spacing = KX_SPACE_RECOMMENDED;
    app->theme_id = KX_THEME_DAY;

    fp = pal_fopen_read(KIWIX_CONFIG_FILE);
    if (!fp) return;
    got = pal_fread(fp, buf, sizeof(buf) - 1);
    pal_fclose(fp);
    buf[got] = '\0';

    if (sscanf(buf, "%d %d %d", &fs, &sp, &th) == 3) {
        if (fs >= 0 && fs < PAL_FONT_COUNT) app->font_size = (pal_font_size_t)fs;
        if (sp >= 0 && sp <= 2) app->line_spacing = (kx_spacing_id_t)sp;
        if (th >= 0 && th <= 2) app->theme_id = (kx_theme_id_t)th;
    }
}

static void save_config(const kiwix_app_t *app)
{
    pal_file_t *fp = pal_fopen_write(KIWIX_CONFIG_FILE);
    char buf[64];
    int n;
    if (!fp) return;
    n = snprintf(buf, sizeof(buf), "%d %d %d\n",
                 (int)app->font_size, (int)app->line_spacing, (int)app->theme_id);
    if (n > 0) pal_fwrite(fp, buf, (size_t)n);
    pal_fclose(fp);
}

static void load_bookmarks(kiwix_app_t *app)
{
    pal_file_t *fp;
    char buf[4096];
    size_t got;
    size_t pos = 0;

    app->bookmark_count = 0;
    fp = pal_fopen_read(KIWIX_BOOKMARK_FILE);
    if (!fp) return;
    got = pal_fread(fp, buf, sizeof(buf) - 1);
    pal_fclose(fp);
    buf[got] = '\0';

    while (pos < got && app->bookmark_count < KIWIX_BOOKMARKS_MAX) {
        size_t eol = pos;
        char *tab;
        while (eol < got && buf[eol] != '\n' && buf[eol] != '\r') eol++;
        buf[eol] = '\0';
        tab = strchr(buf + pos, '\t');
        if (tab) {
            *tab = '\0';
            app->bookmarks[app->bookmark_count].entry_idx = (kx_u32)strtoul(buf + pos, NULL, 10);
            strncpy(app->bookmarks[app->bookmark_count].title, tab + 1, KIWIX_MAX_TITLE - 1);
            app->bookmarks[app->bookmark_count].title[KIWIX_MAX_TITLE - 1] = '\0';
            app->bookmark_count++;
        }
        pos = eol + 1;
        while (pos < got && (buf[pos] == '\n' || buf[pos] == '\r')) pos++;
    }
}

static void save_bookmarks(const kiwix_app_t *app)
{
    pal_file_t *fp = pal_fopen_write(KIWIX_BOOKMARK_FILE);
    int i;
    if (!fp) return;
    for (i = 0; i < app->bookmark_count; i++) {
        char line[KIWIX_MAX_TITLE + 32];
        int n = snprintf(line, sizeof(line), "%u\t%s\n",
                         (unsigned)app->bookmarks[i].entry_idx,
                         app->bookmarks[i].title);
        if (n > 0) pal_fwrite(fp, line, (size_t)n);
    }
    pal_fclose(fp);
}

static void push_recent_search(kiwix_app_t *app, const char *q)
{
    int i;
    if (!q || q[0] == '\0') return;
    for (i = 0; i < app->recent_count; i++) {
        if (strcmp(app->recent_searches[i], q) == 0) {
            if (i > 0) {
                char tmp[64];
                strcpy(tmp, app->recent_searches[i]);
                memmove(&app->recent_searches[1], &app->recent_searches[0],
                        (size_t)i * sizeof(app->recent_searches[0]));
                strcpy(app->recent_searches[0], tmp);
            }
            return;
        }
    }
    if (app->recent_count < KIWIX_RECENT_SEARCHES) {
        memmove(&app->recent_searches[1], &app->recent_searches[0],
                (size_t)app->recent_count * sizeof(app->recent_searches[0]));
        app->recent_count++;
    } else {
        memmove(&app->recent_searches[1], &app->recent_searches[0],
                (size_t)(KIWIX_RECENT_SEARCHES - 1) * sizeof(app->recent_searches[0]));
    }
    strncpy(app->recent_searches[0], q, 63);
    app->recent_searches[0][63] = '\0';
}

static int reader_has_bottom_pill(const kiwix_app_t *app)
{
    if (app->find_banner_active) return 1;
    if (app->focused_link_idx >= 0 && app->focused_link_idx < app->doc.link_count) return 1;
    return 0;
}

static int reader_line_height(const kiwix_app_t *app)
{
    int lh = pal_lcd_font_height_px(app->font_size) + kx_get_line_spacing_px(app->line_spacing);
    return (lh < 13) ? 13 : lh;
}

static int reader_visible_lines(const kiwix_app_t *app)
{
    int sw = KIWIX_SCREEN_W;
    int sh = KIWIX_SCREEN_H;
    int lh = reader_line_height(app);
    int top_y = 32;
    int bot_h = 24 + (reader_has_bottom_pill(app) ? 20 : 0);
    int avail;
    pal_lcd_get_size(&sw, &sh);
    avail = sh - top_y - bot_h;
    if (avail < lh) return 1;
    return avail / lh;
}

static void sync_focused_link_to_cursor(kiwix_app_t *app)
{
    if (app->cursor_line >= 0 && app->cursor_line < app->doc.line_count) {
        app->focused_link_idx = app->doc.lines[app->cursor_line].first_link;
    } else {
        app->focused_link_idx = -1;
    }
}

static void scroll_to_line(kiwix_app_t *app, int line_idx)
{
    int vis = reader_visible_lines(app);
    int max_scroll = (app->doc.line_count > vis) ? (app->doc.line_count - vis) : 0;
    if (line_idx < 0) line_idx = 0;
    if (line_idx >= app->doc.line_count && app->doc.line_count > 0) {
        line_idx = app->doc.line_count - 1;
    }
    app->cursor_line = line_idx;
    if (line_idx < app->scroll_line) {
        app->scroll_line = line_idx;
    } else if (line_idx >= app->scroll_line + vis) {
        app->scroll_line = line_idx - vis + 1;
    }
    if (app->scroll_line > max_scroll) app->scroll_line = max_scroll;
    if (app->scroll_line < 0) app->scroll_line = 0;
    sync_focused_link_to_cursor(app);
}

static void push_history_stack(kx_history_item_t *stk, int *len, kx_history_item_t item)
{
    if (*len < KIWIX_HISTORY_MAX) {
        stk[*len] = item;
        (*len)++;
    } else {
        memmove(&stk[0], &stk[1], sizeof(stk[0]) * (KIWIX_HISTORY_MAX - 1));
        stk[KIWIX_HISTORY_MAX - 1] = item;
    }
}

typedef enum {
    HIST_NEW_NAV = 0,
    HIST_BACK    = 1,
    HIST_FWD     = 2,
    HIST_NONE    = 3
} nav_hist_mode_t;

static kx_bool open_article_ex(kiwix_app_t *app,
                               kx_u32 entry_idx,
                               const char *fragment,
                               nav_hist_mode_t hmode)
{
    zim_dirent_t target;
    size_t read_len = 0;
    zim_decomp_err_t err;
    int sw = KIWIX_SCREEN_W;
    int sh = KIWIX_SCREEN_H;

    if (!app->zim.is_open) return KX_FALSE;

    if (!zim_resolve_redirect(&app->zim, entry_idx, &target) || target.is_special) {
        show_message(app, app->screen, "\xD7\xA9\xD7\x92\xD7\x99\xD7\x90\xD7\x94",
                     "\xD7\x94\xD7\xA2\xD7\xA8\xD7\x9A \xD7\x9C\xD7\x90 \xD7\xA0\xD7\x9E\xD7\xA6\xD7\x90 \xD7\x91\xD7\x9E\xD7\x90\xD7\x92\xD7\xA8");
        return KX_FALSE;
    }

    if (!zim_is_html_mime(&app->zim, target.mime_type)) {
        char info[160];
        snprintf(info, sizeof(info), "Non-text item (%s)",
                 zim_get_mime_str(&app->zim, target.mime_type));
        show_message(app, app->screen, "\xD7\xA4\xD7\xA8\xD7\x99\xD7\x98 \xD7\x9C\xD7\x90 \xD7\xA0\xD7\xAA\xD7\x9E\xD7\x9A", info);
        return KX_FALSE;
    }

    err = zim_read_article(&app->zim, &target,
                           app->raw_html_buf, KIWIX_MAX_ARTICLE_BYTES,
                           &read_len, &app->article_truncated);
    if (err != ZIM_DECOMP_OK) {
        show_message(app, app->screen, "\xD7\xA9\xD7\x92\xD7\x99\xD7\x90\xD7\xAA \xD7\xA7\xD7\xA8\xD7\x99\xD7\x90\xD7\x94", zim_decomp_err_str(err));
        return KX_FALSE;
    }

    if (app->has_article) {
        kx_history_item_t cur_state;
        cur_state.entry_idx = app->cur_ent.index;
        cur_state.scroll_line = app->scroll_line;
        cur_state.cursor_line = app->cursor_line;

        if (hmode == HIST_NEW_NAV) {
            push_history_stack(app->back_stack, &app->back_len, cur_state);
            app->fwd_len = 0;
        } else if (hmode == HIST_BACK) {
            push_history_stack(app->fwd_stack, &app->fwd_len, cur_state);
        } else if (hmode == HIST_FWD) {
            push_history_stack(app->back_stack, &app->back_len, cur_state);
        }
    }

    pal_lcd_get_size(&sw, &sh);
    html_doc_parse(&app->doc, app->raw_html_buf, read_len,
                   sw - 18, app->font_size);

    app->cur_ent = target;
    app->has_article = KX_TRUE;
    app->scroll_line = 0;
    app->cursor_line = 0;
    app->links_sel = 0;
    app->toc_sel = 0;
    app->find_count = 0;
    app->find_cur = 0;
    app->find_banner_active = KX_FALSE;
    sync_focused_link_to_cursor(app);

    if (fragment && fragment[0] != '\0') {
        int aline = html_doc_find_anchor_line(&app->doc, fragment);
        if (aline >= 0) scroll_to_line(app, aline);
    }

    app->screen = KX_SCR_READER;
    return KX_TRUE;
}

static void follow_raw_href(kiwix_app_t *app, const char *raw_href, kx_screen_t err_scr)
{
    kx_u32 target = 0;
    char frag[96];
    zim_href_res_t res;

    res = zim_resolve_href_ex(&app->zim, app->cur_ent.ns, app->cur_ent.url,
                              raw_href, &target, frag, sizeof(frag));
    if (res == ZIM_HREF_SAME_PAGE) {
        int line = html_doc_find_anchor_line(&app->doc, frag);
        if (line >= 0) {
            scroll_to_line(app, line);
            app->screen = KX_SCR_READER;
        } else {
            show_message(app, err_scr, "\xD7\xA2\xD7\x95\xD7\x92\xD7\x9F", "\xD7\x94\xD7\xA1\xD7\xA2\xD7\x99\xD7\xA3 \xD7\x9C\xD7\x90 \xD7\xA0\xD7\x9E\xD7\xA6\xD7\x90");
        }
    } else if (res == ZIM_HREF_ARTICLE) {
        open_article_ex(app, target, frag, HIST_NEW_NAV);
    } else {
        show_message(app, err_scr, "\xD7\xA7\xD7\x99\xD7\xA9\xD7\x95\xD7\xA8 \xD7\x97\xD7\x99\xD7\xA6\xD7\x95\xD7\xA0\xD7\x99", "\xD7\x94\xD7\xA2\xD7\xA8\xD7\x9A \xD7\x90\xD7\x99\xD7\xA0\xD7\x95 \xD7\x91\xD7\xAA\xD7\x95\xD7\x9A \xD7\x94\xD7\xA7\xD7\x95\xD7\x91\xD7\xA5");
    }
}

static kx_bool open_selected_zim(kiwix_app_t *app, int idx)
{
    if (idx < 0 || idx >= app->file_count) return KX_FALSE;
    zim_close(&app->zim);
    app->has_article = KX_FALSE;
    app->back_len = 0;
    app->fwd_len = 0;

    if (!zim_open(&app->zim, app->files[idx].full_path)) {
        show_message(app, KX_SCR_FILE_LIST, "\xD7\xA9\xD7\x92\xD7\x99\xD7\x90\xD7\x94",
                     "\xD7\xA7\xD7\x95\xD7\x91\xD7\xA5 ZIM \xD7\x9C\xD7\x90 \xD7\xAA\xD7\xA7\xD7\x99\xD7\x9F");
        return KX_FALSE;
    }
    app->home_sel = 0;
    app->screen = KX_SCR_HOME;
    return KX_TRUE;
}

static void refresh_search(kiwix_app_t *app)
{
    app->hit_sel = 0;
    app->deep_search_mode = KX_FALSE;
    app->deep_scan_cursor = 0;
    if (app->search_input.len <= 0) {
        app->hit_count = 0;
        return;
    }
    app->hit_count = zim_search_prefix(&app->zim,
                                       app->search_input.buf,
                                       app->hits,
                                       KIWIX_SEARCH_MAX_RESULTS);
}

static void run_deep_title_search(kiwix_app_t *app, kx_bool continue_scan)
{
    kx_u32 next_pos = 0;
    if (app->search_input.len <= 0) return;
    if (!continue_scan) app->deep_scan_cursor = 0;
    app->deep_search_mode = KX_TRUE;
    app->hit_sel = 0;
    app->hit_count = zim_search_title_contains(&app->zim,
                                               app->search_input.buf,
                                               app->deep_scan_cursor,
                                               KIWIX_DEEP_SEARCH_SCAN_LIMIT,
                                               app->hits,
                                               KIWIX_SEARCH_MAX_RESULTS,
                                               &next_pos);
    app->deep_scan_cursor = next_pos;
}

static void refresh_find_in_page(kiwix_app_t *app)
{
    app->find_cur = 0;
    app->find_count = html_doc_find_text(&app->doc,
                                         app->find_input.buf,
                                         app->find_hits,
                                         KIWIX_FIND_MAX_HITS);
}

static void rewrap_preserving_position(kiwix_app_t *app)
{
    int sw = KIWIX_SCREEN_W;
    int sh = KIWIX_SCREEN_H;
    kx_u32 anchor_off = 0;
    int i;

    if (!app->has_article) return;
    if (app->cursor_line >= 0 && app->cursor_line < app->doc.line_count) {
        anchor_off = app->doc.lines[app->cursor_line].offset;
    }
    pal_lcd_get_size(&sw, &sh);
    html_doc_rewrap(&app->doc, sw - 18, app->font_size);

    for (i = 0; i < app->doc.line_count; i++) {
        if (app->doc.lines[i].offset >= anchor_off) {
            scroll_to_line(app, i);
            break;
        }
    }
    if (app->find_banner_active && app->find_input.len > 0) {
        refresh_find_in_page(app);
    }
}

kx_bool kiwix_app_init(kiwix_app_t *app)
{
    if (!app) return KX_FALSE;
    memset(app, 0, sizeof(*app));

    app->raw_html_buf = (char *)pal_malloc(KIWIX_MAX_ARTICLE_BYTES);
    if (!app->raw_html_buf || !html_doc_init(&app->doc)) {
        kiwix_app_shutdown(app);
        return KX_FALSE;
    }

    load_config(app);
    kx_keypad_init(&app->search_input, KX_IME_HEBREW);
    kx_keypad_init(&app->find_input, KX_IME_HEBREW);
    load_bookmarks(app);
    kiwix_app_scan_files(app);
    app->screen = KX_SCR_FILE_LIST;
    return KX_TRUE;
}

void kiwix_app_shutdown(kiwix_app_t *app)
{
    if (!app) return;
    zim_close(&app->zim);
    html_doc_free(&app->doc);
    if (app->raw_html_buf) {
        pal_free(app->raw_html_buf);
        app->raw_html_buf = NULL;
    }
}

void kiwix_app_scan_files(kiwix_app_t *app)
{
    int cnt = pal_scan_zim_files(KIWIX_DEFAULT_DIR, app->files, KIWIX_MAX_ARCHIVE_FILES);
    if (cnt <= 0) {
        cnt = pal_scan_zim_files(KIWIX_FALLBACK_DIR, app->files, KIWIX_MAX_ARCHIVE_FILES);
    }
    app->file_count = (cnt > 0) ? cnt : 0;
    app->file_sel = 0;
}

/* ==================== RENDERING ==================== */

static void draw_header(const kx_theme_palette_t *th, int sw,
                        kx_icon_id_t icon, const char *title, const char *badge)
{
    pal_align_t al = kx_utf8_has_hebrew(title, -1) ? PAL_ALIGN_RIGHT : PAL_ALIGN_LEFT;
    pal_lcd_fill_rect(0, 0, sw, 28, th->header_bg);
    pal_lcd_fill_rect(0, 28, sw, 2, th->header_accent);

    kx_ui_draw_icon(6, 9, icon, th->header_fg);

    if (badge && badge[0] != '\0') {
        kx_ui_draw_badge(sw - 54, 5, 48, 18, badge, th->badge_bg, th->badge_fg);
        pal_lcd_draw_text_utf8(20, 4, sw - 78, 20, title, -1,
                               th->header_fg, th->header_bg,
                               PAL_FONT_RECOMMENDED, al, KX_TRUE);
    } else {
        pal_lcd_draw_text_utf8(20, 4, sw - 26, 20, title, -1,
                               th->header_fg, th->header_bg,
                               PAL_FONT_RECOMMENDED, al, KX_TRUE);
    }
}

static void draw_softkeys(const kx_theme_palette_t *th, int sw, int sh,
                          const char *left, const char *mid, const char *right)
{
    int y = sh - 22;
    int col = sw / 3;
    pal_lcd_fill_rect(0, y, sw, 22, th->softkey_bg);
    pal_lcd_draw_hline(0, y, sw, th->border);
    if (left && left[0]) {
        pal_lcd_draw_text_utf8(5, y + 3, col - 5, 16, left, -1,
                               th->softkey_fg, th->softkey_bg,
                               PAL_FONT_COMPACT, PAL_ALIGN_LEFT, KX_TRUE);
    }
    if (mid && mid[0]) {
        kx_ui_draw_card(col + 4, y + 2, col - 8, 18, th->header_bg, th->header_accent);
        pal_lcd_draw_text_utf8(col + 6, y + 3, col - 12, 16, mid, -1,
                               th->header_fg, th->header_bg,
                               PAL_FONT_COMPACT, PAL_ALIGN_CENTER, KX_TRUE);
    }
    if (right && right[0]) {
        pal_lcd_draw_text_utf8(col * 2, y + 3, sw - col * 2 - 5, 16, right, -1,
                               th->softkey_fg, th->softkey_bg,
                               PAL_FONT_COMPACT, PAL_ALIGN_RIGHT, KX_TRUE);
    }
}

static void render_file_list(const kiwix_app_t *app, const kx_theme_palette_t *th, int sw, int sh)
{
    int y = 35;
    int row_h = 40;
    int max_rows = (sh - 62) / row_h;
    int start = 0;
    int i;

    draw_header(th, sw, KX_ICON_BOOK, "Kiwix V2000", "ZIM");

    if (app->file_count == 0) {
        kx_ui_draw_card(10, 56, sw - 20, 96, th->surface, th->border);
        pal_lcd_draw_text_utf8(16, 70, sw - 32, 22,
                               "\xD7\x9C\xD7\x90 \xD7\xA0\xD7\x9E\xD7\xA6\xD7\x90\xD7\x95 \xD7\xA7\xD7\x91\xD7\xA6\xD7\x99 ZIM",
                               -1, th->fg, th->surface, PAL_FONT_RECOMMENDED, PAL_ALIGN_CENTER, KX_TRUE);
        pal_lcd_draw_text_utf8(16, 98, sw - 32, 20,
                               "E:\\ZIM\\*.zim / *.zimaa",
                               -1, th->muted, th->surface, PAL_FONT_COMPACT, PAL_ALIGN_CENTER, KX_FALSE);
        draw_softkeys(th, sw, sh, "\xD7\xA1\xD7\xA8\xD7\x95\xD7\xA7", "", "\xD7\x99\xD7\xA6\xD7\x99\xD7\x90\xD7\x94");
        return;
    }

    if (app->file_sel >= max_rows) start = app->file_sel - max_rows + 1;
    for (i = start; i < app->file_count && (i - start) < max_rows; i++) {
        kx_bool sel = (i == app->file_sel);
        kx_u16 bg = sel ? th->sel_bg : th->surface;
        kx_u16 brd = sel ? th->header_accent : th->border;
        kx_u16 fg = sel ? th->sel_fg : th->fg;
        kx_u16 sub = sel ? th->sel_fg : th->muted;
        char sz[32];
        char meta[64];

        format_size_str(app->files[i].size_bytes, sz, sizeof(sz));
        snprintf(meta, sizeof(meta), "%s%s", sz, app->files[i].is_split ? " | Split FAT32" : "");

        kx_ui_draw_card(6, y, sw - 16, row_h - 4, bg, brd);
        kx_ui_draw_icon(12, y + 6, KX_ICON_FOLDER, fg);
        pal_lcd_draw_text_utf8(26, y + 3, sw - 40, 16, app->files[i].name, -1,
                               fg, bg, PAL_FONT_RECOMMENDED, PAL_ALIGN_LEFT, sel);
        pal_lcd_draw_text_utf8(26, y + 20, sw - 40, 14, meta, -1,
                               sub, bg, PAL_FONT_COMPACT, PAL_ALIGN_LEFT, KX_FALSE);
        y += row_h;
    }
    kx_ui_draw_scrollbar(sw - 5, 35, sh - 62, app->file_count, max_rows, start, th->surface, th->heading_bar);
    draw_softkeys(th, sw, sh, "\xD7\xA1\xD7\xA8\xD7\x95\xD7\xA7", "\xD7\xA4\xD7\xAA\xD7\x97", "\xD7\x99\xD7\xA6\xD7\x99\xD7\x90\xD7\x94");
}

static void render_home(const kiwix_app_t *app, const kx_theme_palette_t *th, int sw, int sh)
{
    static const kx_icon_id_t icons[6] = {
        KX_ICON_SEARCH, KX_ICON_HOME, KX_ICON_DICE,
        KX_ICON_STAR, KX_ICON_SETTINGS, KX_ICON_FOLDER
    };
    static const char *const labels[6] = {
        "\xD7\x97\xD7\x99\xD7\xA4\xD7\x95\xD7\xA9 \xD7\xA2\xD7\xA8\xD7\x9A",                   /* חיפוש ערך */
        "\xD7\xA2\xD7\x9E\xD7\x95\xD7\x93 \xD7\xA8\xD7\x90\xD7\xA9\xD7\x99",                   /* עמוד ראשי */
        "\xD7\xA2\xD7\xA8\xD7\x9A \xD7\x90\xD7\xA7\xD7\xA8\xD7\x90\xD7\x99",                   /* ערך אקראי */
        "\xD7\xA1\xD7\x99\xD7\x9E\xD7\xA0\xD7\x99\xD7\x95\xD7\xAA",                           /* סימניות */
        "\xD7\xA4\xD7\x95\xD7\xA0\xD7\x98\xD7\x99\xD7\x9D \xD7\x95\xD7\xAA\xD7\xA6\xD7\x95\xD7\x92\xD7\x94", /* פונטים ותצוגה */
        "\xD7\x94\xD7\x97\xD7\x9C\xD7\xA3 \xD7\xA7\xD7\x95\xD7\x91\xD7\xA5 ZIM"                /* החלף קובץ ZIM */
    };
    char info[96];
    char sz[32];
    int y = 78;
    int i;

    draw_header(th, sw, KX_ICON_BOOK, app->zim.meta_title, app->zim.meta_lang);

    /* Archive summary card */
    format_size_str(split_file_total_size(&app->zim.sf), sz, sizeof(sz));
    snprintf(info, sizeof(info), "v%u | %u \xD7\xA2\xD7\xA8\xD7\x9B\xD7\x99\xD7\x9D | %s",
             (unsigned)app->zim.hdr.major_version,
             (unsigned)app->zim.hdr.entry_count, sz);
    kx_ui_draw_card(6, 34, sw - 12, 36, th->surface, th->border);
    pal_lcd_draw_text_utf8(12, 37, sw - 24, 15, app->zim.meta_title, -1,
                           th->heading_fg, th->surface, PAL_FONT_RECOMMENDED,
                           kx_utf8_has_hebrew(app->zim.meta_title, -1) ? PAL_ALIGN_RIGHT : PAL_ALIGN_LEFT,
                           KX_TRUE);
    pal_lcd_draw_text_utf8(12, 53, sw - 24, 14, info, -1,
                           th->muted, th->surface, PAL_FONT_COMPACT, PAL_ALIGN_LEFT, KX_FALSE);

    for (i = 0; i < 6; i++) {
        kx_bool sel = (i == app->home_sel);
        kx_u16 bg = sel ? th->sel_bg : th->surface;
        kx_u16 brd = sel ? th->header_accent : th->border;
        kx_u16 fg = sel ? th->sel_fg : th->fg;
        char knum[4];
        snprintf(knum, sizeof(knum), "%d", i + 1);

        kx_ui_draw_card(6, y, sw - 12, 32, bg, brd);
        kx_ui_draw_badge(11, y + 7, 18, 18, knum, sel ? th->header_accent : th->badge_bg, th->badge_fg);
        kx_ui_draw_icon(sw - 24, y + 11, icons[i], fg);
        pal_lcd_draw_text_utf8(34, y + 6, sw - 64, 20, labels[i], -1,
                               fg, bg, PAL_FONT_RECOMMENDED, PAL_ALIGN_RIGHT, sel);
        y += 35;
    }
    draw_softkeys(th, sw, sh, "\xD7\xA7\xD7\x91\xD7\xA6\xD7\x99\xD7\x9D", "\xD7\x91\xD7\x97\xD7\xA8", "\xD7\x97\xD7\x96\xD7\x95\xD7\xA8");
}

static void render_search(const kiwix_app_t *app, const kx_theme_palette_t *th, int sw, int sh)
{
    int y = 68;
    int row_h = 26;
    int max_rows = (sh - 94) / row_h;
    int start = 0;
    int i;
    pal_align_t q_align;

    draw_header(th, sw, KX_ICON_SEARCH,
                app->deep_search_mode ? "\xD7\x97\xD7\x99\xD7\xA4\xD7\x95\xD7\xA9 \xD7\x9E\xD7\x95\xD7\xA8\xD7\x97\xD7\x91" : "\xD7\x97\xD7\x99\xD7\xA4\xD7\x95\xD7\xA9 \xD7\xA2\xD7\xA8\xD7\x9A",
                kx_keypad_mode_label(app->search_input.mode));

    kx_ui_draw_card(6, 34, sw - 12, 28, th->surface, th->heading_bar);
    q_align = kx_utf8_has_hebrew(app->search_input.buf, app->search_input.len)
                  ? PAL_ALIGN_RIGHT : PAL_ALIGN_LEFT;
    pal_lcd_draw_text_utf8(12, 38, sw - 24, 20,
                           (app->search_input.len > 0) ? app->search_input.buf : "*=\xD7\xA9\xD7\xA4\xD7\x94  #=\xD7\x9E\xD7\x97\xD7\xA7",
                           -1,
                           (app->search_input.len > 0) ? th->fg : th->muted,
                           th->surface, PAL_FONT_RECOMMENDED, q_align, KX_FALSE);

    if (app->search_input.len == 0 && app->recent_count > 0) {
        pal_lcd_draw_text_utf8(8, y, sw - 16, 15, "\xD7\x97\xD7\x99\xD7\xA4\xD7\x95\xD7\xA9\xD7\x99\xD7\x9D \xD7\x90\xD7\x97\xD7\xA8\xD7\x95\xD7\xA0\xD7\x99\xD7\x9D:",
                               -1, th->muted, th->bg, PAL_FONT_COMPACT, PAL_ALIGN_RIGHT, KX_TRUE);
        y += 18;
        for (i = 0; i < app->recent_count && i < max_rows - 1; i++) {
            kx_bool sel = (i == app->hit_sel);
            kx_u16 bg = sel ? th->sel_bg : th->surface;
            kx_u16 fg = sel ? th->sel_fg : th->fg;
            pal_align_t al = kx_utf8_has_hebrew(app->recent_searches[i], -1) ? PAL_ALIGN_RIGHT : PAL_ALIGN_LEFT;
            kx_ui_draw_card(6, y, sw - 12, row_h - 3, bg, th->border);
            pal_lcd_draw_text_utf8(12, y + 3, sw - 24, 18, app->recent_searches[i], -1,
                                   fg, bg, PAL_FONT_RECOMMENDED, al, sel);
            y += row_h;
        }
    } else if (app->hit_count == 0 && app->search_input.len > 0) {
        kx_ui_draw_card(10, 82, sw - 20, 62, th->surface, th->border);
        pal_lcd_draw_text_utf8(14, 88, sw - 28, 20, "\xD7\x9C\xD7\x90 \xD7\xA0\xD7\x9E\xD7\xA6\xD7\x90\xD7\x95 \xD7\xAA\xD7\x95\xD7\xA6\xD7\x90\xD7\x95\xD7\xAA \xD7\x91\xD7\xAA\xD7\x97\xD7\x99\xD7\x9C\xD7\xAA \xD7\x9B\xD7\x95\xD7\xAA\xD7\xA8\xD7\xAA",
                               -1, th->fg, th->surface, PAL_FONT_COMPACT, PAL_ALIGN_CENTER, KX_FALSE);
        pal_lcd_draw_text_utf8(14, 112, sw - 28, 18, "\xD7\x9C\xD7\x97\xD7\xA5 \xD7\x9E\xD7\xA7\xD7\xA9 \xD7\xA9\xD7\x9E\xD7\x90\xD7\x9C\xD7\x99 \xD7\x9C\xD7\x97\xD7\x99\xD7\xA4\xD7\x95\xD7\xA9 \xD7\x9E\xD7\x95\xD7\xA8\xD7\x97\xD7\x91",
                               -1, th->link_fg, th->surface, PAL_FONT_COMPACT, PAL_ALIGN_CENTER, KX_TRUE);
    } else {
        if (app->hit_sel >= max_rows) start = app->hit_sel - max_rows + 1;
        for (i = start; i < app->hit_count && (i - start) < max_rows; i++) {
            kx_bool sel = (i == app->hit_sel);
            kx_u16 bg = sel ? th->sel_bg : ((i & 1) ? th->surface : th->bg);
            kx_u16 fg = sel ? th->sel_fg : th->fg;
            pal_align_t al = kx_utf8_has_hebrew(app->hits[i].title, -1) ? PAL_ALIGN_RIGHT : PAL_ALIGN_LEFT;
            pal_lcd_fill_rect(4, y, sw - 12, row_h - 1, bg);
            pal_lcd_draw_hline(4, y + row_h - 1, sw - 12, th->border);
            pal_lcd_draw_text_utf8(8, y + 3, sw - 20, 19, app->hits[i].title, -1,
                                   fg, bg, PAL_FONT_RECOMMENDED, al, sel);
            y += row_h;
        }
        kx_ui_draw_scrollbar(sw - 5, 68, sh - 94, app->hit_count, max_rows, start, th->surface, th->heading_bar);
    }

    draw_softkeys(th, sw, sh,
                  app->deep_search_mode ? "\xD7\x94\xD7\x9E\xD7\xA9\xD7\x9A" : "\xD7\x9E\xD7\x95\xD7\xA8\xD7\x97\xD7\x91",
                  "\xD7\xA4\xD7\xAA\xD7\x97",
                  (app->search_input.len > 0) ? "\xD7\x9E\xD7\x97\xD7\xA7" : "\xD7\x97\xD7\x96\xD7\x95\xD7\xA8");
}

static kx_bool line_has_find_match(const kiwix_app_t *app, int line_idx, kx_bool *out_is_current)
{
    int i;
    *out_is_current = KX_FALSE;
    if (!app->find_banner_active || app->find_count <= 0) return KX_FALSE;
    for (i = 0; i < app->find_count; i++) {
        if (app->find_hits[i].line_idx == line_idx) {
            if (i == app->find_cur) *out_is_current = KX_TRUE;
            return KX_TRUE;
        }
    }
    return KX_FALSE;
}

static void render_reader(const kiwix_app_t *app, const kx_theme_palette_t *th, int sw, int sh)
{
    int vis = reader_visible_lines(app);
    int lh = reader_line_height(app);
    int y = 32;
    int i;
    char badge[24];
    int pct = 100;
    const char *mid_btn = "\xD7\x90\xD7\x99\xD7\xA9\xD7\x95\xD7\xA8";

    if (app->doc.line_count > vis && app->doc.line_count > 0) {
        pct = ((app->scroll_line + vis) * 100) / app->doc.line_count;
        if (pct > 100) pct = 100;
    }
    snprintf(badge, sizeof(badge), "%d%%", pct);
    draw_header(th, sw, KX_ICON_BOOK, zim_dirent_display_title(&app->cur_ent), badge);

    for (i = 0; i < vis; i++) {
        int line_idx = app->scroll_line + i;
        if (line_idx >= app->doc.line_count) break;
        {
            const html_line_t *ln = &app->doc.lines[line_idx];
            kx_bool is_cur = (line_idx == app->cursor_line);
            kx_bool has_lnk = (ln->link_count > 0);
            kx_bool is_find_cur = KX_FALSE;
            kx_bool has_find = line_has_find_match(app, line_idx, &is_find_cur);
            kx_u16 bg = th->bg;
            kx_u16 fg = th->fg;
            pal_align_t al = ln->is_rtl ? PAL_ALIGN_RIGHT : PAL_ALIGN_LEFT;
            int tx = 6;
            int tw = sw - 16;

            if (ln->heading_level > 0) {
                fg = th->heading_fg;
                bg = th->surface;
            } else if (ln->is_quote) {
                bg = th->surface;
                fg = th->muted;
            } else if (has_lnk) {
                fg = th->link_fg;
                bg = th->link_bg_tint;
            }

            if (has_find) {
                bg = is_find_cur ? th->find_bg : th->link_bg_tint;
                fg = is_find_cur ? th->find_fg : th->fg;
            } else if (is_cur && has_lnk) {
                bg = th->sel_bg;
                fg = th->sel_fg;
            } else if (is_cur) {
                bg = th->surface;
            }

            if (bg != th->bg) {
                pal_lcd_fill_rect(2, y, sw - 9, lh, bg);
            }
            if (is_cur && !has_lnk) {
                pal_lcd_draw_hline(2, y + lh - 1, sw - 9, th->border);
            }

            if (ln->heading_level > 0) {
                int bar_x = ln->is_rtl ? (sw - 10) : 3;
                pal_lcd_fill_rect(bar_x, y + 1, 3, lh - 2, th->heading_bar);
                if (ln->heading_level <= 2) {
                    pal_lcd_draw_hline(6, y + lh - 1, sw - 16, th->border);
                }
                tx = ln->is_rtl ? 6 : 9;
                tw = sw - 20;
            } else if (ln->is_quote) {
                int bar_x = ln->is_rtl ? (sw - 9) : 4;
                pal_lcd_fill_rect(bar_x, y + 2, 2, lh - 4, th->muted);
                tx = ln->is_rtl ? 6 : 10;
                tw = sw - 20;
            }

            if (ln->len > 0) {
                pal_lcd_draw_text_utf8(tx, y + 1, tw, lh - 2,
                                       app->doc.text + ln->offset, (int)ln->len,
                                       fg, bg, app->font_size, al,
                                       (ln->heading_level > 0) ? KX_TRUE : KX_FALSE);
            }
        }
        y += lh;
    }

    kx_ui_draw_scrollbar(sw - 5, 32, vis * lh,
                         app->doc.line_count, vis, app->scroll_line,
                         th->surface, th->heading_bar);

    /* Bottom status pill: Find-in-Page OR Active Link Preview */
    if (app->find_banner_active) {
        char fstat[96];
        int py = sh - 42;
        kx_ui_draw_card(4, py, sw - 8, 19, th->find_bg, th->heading_bar);
        if (app->find_count > 0) {
            snprintf(fstat, sizeof(fstat), "%d/%d: %s",
                     app->find_cur + 1, app->find_count, app->find_input.buf);
        } else {
            snprintf(fstat, sizeof(fstat), "0/0: %s", app->find_input.buf);
        }
        pal_lcd_draw_text_utf8(8, py + 2, sw - 16, 15, fstat, -1,
                               th->find_fg, th->find_bg, PAL_FONT_COMPACT, PAL_ALIGN_CENTER, KX_TRUE);
        mid_btn = "\xD7\x94\xD7\x91\xD7\x90"; /* הבא */
    } else if (app->focused_link_idx >= 0 && app->focused_link_idx < app->doc.link_count) {
        char lstat[KIWIX_MAX_TITLE + 24];
        int py = sh - 42;
        const html_line_t *cln = &app->doc.lines[app->cursor_line];
        int rel_idx = (app->focused_link_idx - cln->first_link) + 1;
        if (cln->link_count > 1) {
            snprintf(lstat, sizeof(lstat), "[%d/%d] %s",
                     rel_idx, (int)cln->link_count,
                     app->doc.links[app->focused_link_idx].label);
        } else {
            snprintf(lstat, sizeof(lstat), "%s", app->doc.links[app->focused_link_idx].label);
        }
        kx_ui_draw_card(4, py, sw - 8, 19, th->sel_bg, th->header_accent);
        kx_ui_draw_icon(8, py + 4, KX_ICON_LINK, th->sel_fg);
        pal_lcd_draw_text_utf8(22, py + 2, sw - 28, 15, lstat, -1,
                               th->sel_fg, th->sel_bg, PAL_FONT_COMPACT,
                               kx_utf8_has_hebrew(lstat, -1) ? PAL_ALIGN_RIGHT : PAL_ALIGN_LEFT,
                               KX_TRUE);
        mid_btn = "\xD7\xA4\xD7\xAA\xD7\x97"; /* פתח */
    }

    draw_softkeys(th, sw, sh, "\xD7\xAA\xD7\xA4\xD7\xA8\xD7\x99\xD7\x98", mid_btn, "\xD7\x97\xD7\x96\xD7\x95\xD7\xA8");
}

static void render_find_in_page(const kiwix_app_t *app, const kx_theme_palette_t *th, int sw, int sh)
{
    char count_str[64];
    pal_align_t q_al;

    draw_header(th, sw, KX_ICON_FIND, "\xD7\x97\xD7\x99\xD7\xA4\xD7\x95\xD7\xA9 \xD7\x91\xD7\xAA\xD7\x95\xD7\x9A \xD7\x94\xD7\xA2\xD7\xA8\xD7\x9A",
                kx_keypad_mode_label(app->find_input.mode));

    kx_ui_draw_card(8, 42, sw - 16, 32, th->surface, th->heading_bar);
    q_al = kx_utf8_has_hebrew(app->find_input.buf, app->find_input.len) ? PAL_ALIGN_RIGHT : PAL_ALIGN_LEFT;
    pal_lcd_draw_text_utf8(14, 47, sw - 28, 22,
                           (app->find_input.len > 0) ? app->find_input.buf : "\xD7\x94\xD7\xA7\xD7\x9C\xD7\x93 \xD7\x9E\xD7\x99\xD7\x9C\xD7\x94 \xD7\x9C\xD7\x97\xD7\x99\xD7\xA4\xD7\x95\xD7\xA9...",
                           -1,
                           (app->find_input.len > 0) ? th->fg : th->muted,
                           th->surface, PAL_FONT_RECOMMENDED, q_al, KX_FALSE);

    snprintf(count_str, sizeof(count_str), "\xD7\xA0\xD7\x9E\xD7\xA6\xD7\x90\xD7\x95 %d \xD7\xAA\xD7\x95\xD7\xA6\xD7\x90\xD7\x95\xD7\xAA \xD7\x91\xD7\xA2\xD7\xA8\xD7\x9A",
             app->find_count);
    kx_ui_draw_card(8, 86, sw - 16, 76, th->surface, th->border);
    pal_lcd_draw_text_utf8(14, 96, sw - 28, 22, count_str, -1,
                           app->find_count > 0 ? th->heading_fg : th->muted,
                           th->surface, PAL_FONT_RECOMMENDED, PAL_ALIGN_CENTER, KX_TRUE);
    pal_lcd_draw_text_utf8(14, 126, sw - 28, 20,
                           "* = \xD7\x94\xD7\x97\xD7\x9C\xD7\xA3 \xD7\xA9\xD7\xA4\xD7\x94   # = \xD7\x9E\xD7\x97\xD7\xA7",
                           -1, th->muted, th->surface, PAL_FONT_COMPACT, PAL_ALIGN_CENTER, KX_FALSE);

    draw_softkeys(th, sw, sh, "\xD7\xA0\xD7\xA7\xD7\x94", "\xD7\xA7\xD7\xA4\xD7\x95\xD7\xA5", "\xD7\x91\xD7\x99\xD7\x98\xD7\x95\xD7\x9C");
}

static void render_links(const kiwix_app_t *app, const kx_theme_palette_t *th, int sw, int sh)
{
    int y = 34;
    int row_h = 26;
    int max_rows = (sh - 60) / row_h;
    int start = 0;
    int i;
    char badge[16];

    snprintf(badge, sizeof(badge), "%d", app->doc.link_count);
    draw_header(th, sw, KX_ICON_LINK, "\xD7\xA7\xD7\x99\xD7\xA9\xD7\x95\xD7\xA8\xD7\x99\xD7\x9D \xD7\x91\xD7\xA2\xD7\x9E\xD7\x95\xD7\x93", badge);

    if (app->doc.link_count == 0) {
        pal_lcd_draw_text_utf8(10, 80, sw - 20, 20, "\xD7\x90\xD7\x99\xD7\x9F \xD7\xA7\xD7\x99\xD7\xA9\xD7\x95\xD7\xA8\xD7\x99\xD7\x9D \xD7\x91\xD7\xA2\xD7\xA8\xD7\x9A \xD7\x96\xD7\x94",
                               -1, th->muted, th->bg, PAL_FONT_RECOMMENDED, PAL_ALIGN_CENTER, KX_FALSE);
    } else {
        if (app->links_sel >= max_rows) start = app->links_sel - max_rows + 1;
        for (i = start; i < app->doc.link_count && (i - start) < max_rows; i++) {
            kx_bool sel = (i == app->links_sel);
            kx_u16 bg = sel ? th->sel_bg : ((i & 1) ? th->surface : th->bg);
            kx_u16 fg = sel ? th->sel_fg : th->link_fg;
            pal_align_t al = kx_utf8_has_hebrew(app->doc.links[i].label, -1) ? PAL_ALIGN_RIGHT : PAL_ALIGN_LEFT;
            pal_lcd_fill_rect(4, y, sw - 12, row_h - 1, bg);
            pal_lcd_draw_text_utf8(8, y + 3, sw - 20, 18, app->doc.links[i].label, -1,
                                   fg, bg, PAL_FONT_RECOMMENDED, al, sel);
            y += row_h;
        }
        kx_ui_draw_scrollbar(sw - 5, 34, sh - 60, app->doc.link_count, max_rows, start, th->surface, th->heading_bar);
    }
    draw_softkeys(th, sw, sh, "", "\xD7\xA4\xD7\xAA\xD7\x97", "\xD7\x97\xD7\x96\xD7\x95\xD7\xA8");
}

static void render_toc(const kiwix_app_t *app, const kx_theme_palette_t *th, int sw, int sh)
{
    int y = 34;
    int row_h = 26;
    int max_rows = (sh - 60) / row_h;
    int start = 0;
    int i;
    char badge[16];

    snprintf(badge, sizeof(badge), "%d", app->doc.heading_count);
    draw_header(th, sw, KX_ICON_TOC, "\xD7\xAA\xD7\x95\xD7\x9B\xD7\x9F \xD7\xA2\xD7\xA0\xD7\x99\xD7\x99\xD7\xA0\xD7\x99\xD7\x9D", badge);

    if (app->doc.heading_count == 0) {
        pal_lcd_draw_text_utf8(10, 80, sw - 20, 20, "\xD7\x90\xD7\x99\xD7\x9F \xD7\x9B\xD7\x95\xD7\xAA\xD7\xA8\xD7\x95\xD7\xAA \xD7\xA4\xD7\xA8\xD7\xA7\xD7\x99\xD7\x9D",
                               -1, th->muted, th->bg, PAL_FONT_RECOMMENDED, PAL_ALIGN_CENTER, KX_FALSE);
    } else {
        if (app->toc_sel >= max_rows) start = app->toc_sel - max_rows + 1;
        for (i = start; i < app->doc.heading_count && (i - start) < max_rows; i++) {
            kx_bool sel = (i == app->toc_sel);
            kx_u16 bg = sel ? th->sel_bg : ((i & 1) ? th->surface : th->bg);
            kx_u16 fg = sel ? th->sel_fg : th->heading_fg;
            int indent = ((int)app->doc.headings[i].level - 1) * 8;
            pal_align_t al = kx_utf8_has_hebrew(app->doc.headings[i].title, -1) ? PAL_ALIGN_RIGHT : PAL_ALIGN_LEFT;
            pal_lcd_fill_rect(4, y, sw - 12, row_h - 1, bg);
            pal_lcd_draw_text_utf8(8, y + 3, sw - 20 - indent, 18, app->doc.headings[i].title, -1,
                                   fg, bg, PAL_FONT_RECOMMENDED, al,
                                   app->doc.headings[i].level <= 2 ? KX_TRUE : sel);
            y += row_h;
        }
        kx_ui_draw_scrollbar(sw - 5, 34, sh - 60, app->doc.heading_count, max_rows, start, th->surface, th->heading_bar);
    }
    draw_softkeys(th, sw, sh, "", "\xD7\xA7\xD7\xA4\xD7\x95\xD7\xA5", "\xD7\x97\xD7\x96\xD7\x95\xD7\xA8");
}

static void render_bookmarks(const kiwix_app_t *app, const kx_theme_palette_t *th, int sw, int sh)
{
    int y = 34;
    int row_h = 26;
    int max_rows = (sh - 60) / row_h;
    int start = 0;
    int i;

    draw_header(th, sw, KX_ICON_STAR, "\xD7\xA1\xD7\x99\xD7\x9E\xD7\xA0\xD7\x99\xD7\x95\xD7\xAA", NULL);
    if (app->bookmark_count == 0) {
        pal_lcd_draw_text_utf8(10, 80, sw - 20, 20, "\xD7\x90\xD7\x99\xD7\x9F \xD7\xA1\xD7\x99\xD7\x9E\xD7\xA0\xD7\x99\xD7\x95\xD7\xAA \xD7\xA9\xD7\x9E\xD7\x95\xD7\xA8\xD7\x95\xD7\xAA",
                               -1, th->muted, th->bg, PAL_FONT_RECOMMENDED, PAL_ALIGN_CENTER, KX_FALSE);
    } else {
        if (app->bookmark_sel >= max_rows) start = app->bookmark_sel - max_rows + 1;
        for (i = start; i < app->bookmark_count && (i - start) < max_rows; i++) {
            kx_bool sel = (i == app->bookmark_sel);
            kx_u16 bg = sel ? th->sel_bg : ((i & 1) ? th->surface : th->bg);
            kx_u16 fg = sel ? th->sel_fg : th->fg;
            pal_align_t al = kx_utf8_has_hebrew(app->bookmarks[i].title, -1) ? PAL_ALIGN_RIGHT : PAL_ALIGN_LEFT;
            pal_lcd_fill_rect(4, y, sw - 12, row_h - 1, bg);
            pal_lcd_draw_text_utf8(8, y + 3, sw - 20, 18, app->bookmarks[i].title, -1,
                                   fg, bg, PAL_FONT_RECOMMENDED, al, sel);
            y += row_h;
        }
        kx_ui_draw_scrollbar(sw - 5, 34, sh - 60, app->bookmark_count, max_rows, start, th->surface, th->heading_bar);
    }
    draw_softkeys(th, sw, sh, "\xD7\x9E\xD7\x97\xD7\xA7(#)", "\xD7\xA4\xD7\xAA\xD7\x97", "\xD7\x97\xD7\x96\xD7\x95\xD7\xA8");
}

static void render_settings(const kiwix_app_t *app, const kx_theme_palette_t *th, int sw, int sh)
{
    const kx_font_profile_t *fp = kx_get_font_profile(app->font_size);
    char row0[96], row1[96], row2[96];
    const char *rows[4];
    int y = 36;
    int i;

    draw_header(th, sw, KX_ICON_FONT, "\xD7\xA4\xD7\x95\xD7\xA0\xD7\x98\xD7\x99\xD7\x9D \xD7\x95\xD7\xAA\xD7\xA6\xD7\x95\xD7\x92\xD7\x94", NULL);

    snprintf(row0, sizeof(row0), "\xD7\x92\xD7\x95\xD7\x93\xD7\x9C \xD7\x98\xD7\xA7\xD7\xA1\xD7\x98: %s", fp->name_he);
    snprintf(row1, sizeof(row1), "\xD7\xA8\xD7\x99\xD7\x95\xD7\x95\xD7\x97 \xD7\xA9\xD7\x95\xD7\xA8\xD7\x95\xD7\xAA: %s", kx_get_spacing_label(app->line_spacing));
    snprintf(row2, sizeof(row2), "\xD7\xA2\xD7\xA8\xD7\x9B\xD7\xAA \xD7\xA6\xD7\x91\xD7\xA2: %s", th->label_he);
    rows[0] = row0;
    rows[1] = row1;
    rows[2] = row2;
    rows[3] = "\xD7\x90\xD7\x99\xD7\xA4\xD7\x95\xD7\xA1 \xD7\x9C\xD7\x91\xD7\xA8\xD7\x99\xD7\xA8\xD7\xAA \xD7\x9E\xD7\x97\xD7\x93\xD7\x9C \xD7\x9E\xD7\x95\xD7\x9E\xD7\x9C\xD7\xA6\xD7\xAA";

    for (i = 0; i < 4; i++) {
        kx_bool sel = (i == app->settings_sel);
        kx_u16 bg = sel ? th->sel_bg : th->surface;
        kx_u16 fg = sel ? th->sel_fg : th->fg;
        kx_ui_draw_card(6, y, sw - 12, 28, bg, sel ? th->header_accent : th->border);
        pal_lcd_draw_text_utf8(12, y + 5, sw - 24, 18, rows[i], -1,
                               fg, bg, PAL_FONT_COMPACT, PAL_ALIGN_RIGHT, sel);
        y += 32;
    }

    /* Live Font & Theme Preview Card */
    kx_ui_draw_card(6, y + 6, sw - 12, sh - y - 34, th->bg, th->heading_bar);
    pal_lcd_draw_text_utf8(12, y + 10, sw - 24, 15, fp->desc_he, -1,
                           th->muted, th->bg, PAL_FONT_COMPACT, PAL_ALIGN_RIGHT, KX_FALSE);
    {
        int lh = pal_lcd_font_height_px(app->font_size) + kx_get_line_spacing_px(app->line_spacing);
        int py = y + 30;
        pal_lcd_draw_text_utf8(12, py, sw - 24, lh,
                               "\xD7\x9B\xD7\x95\xD7\xAA\xD7\xA8\xD7\xAA \xD7\x9C\xD7\x93\xD7\x95\xD7\x92\xD7\x9E\xD7\x94",
                               -1, th->heading_fg, th->bg, app->font_size, PAL_ALIGN_RIGHT, KX_TRUE);
        py += lh;
        if (py + lh < sh - 30) {
            pal_lcd_draw_text_utf8(12, py, sw - 24, lh,
                                   "\xD7\x98\xD7\xA7\xD7\xA1\xD7\x98 \xD7\xA8\xD7\x92\xD7\x99\xD7\x9C \xD7\xA7\xD7\xA8\xD7\x99\xD7\x90 \xD7\x91\xD7\xA2\xD7\x91\xD7\xA8\xD7\x99\xD7\xAA ABC",
                                   -1, th->fg, th->bg, app->font_size, PAL_ALIGN_RIGHT, KX_FALSE);
        }
        py += lh;
        if (py + lh < sh - 30) {
            pal_lcd_draw_text_utf8(12, py, sw - 24, lh,
                                   "\xD7\xA7\xD7\x99\xD7\xA9\xD7\x95\xD7\xA8 \xD7\x9C\xD7\xA2\xD7\xA8\xD7\x9A \xD7\xA0\xD7\x95\xD7\xA1\xD7\xA3",
                                   -1, th->link_fg, th->bg, app->font_size, PAL_ALIGN_RIGHT, KX_FALSE);
        }
    }

    draw_softkeys(th, sw, sh, "", "\xD7\xA9\xD7\xA0\xD7\x94", "\xD7\xA9\xD7\x9E\xD7\x95\xD7\xA8");
}

static void render_menu(const kiwix_app_t *app, const kx_theme_palette_t *th, int sw, int sh)
{
    static const char *const labels[10] = {
        "1. \xD7\x97\xD7\x99\xD7\xA4\xD7\x95\xD7\xA9 \xD7\xA2\xD7\xA8\xD7\x9A",                   /* חיפוש ערך */
        "2. \xD7\x97\xD7\x99\xD7\xA4\xD7\x95\xD7\xA9 \xD7\x91\xD7\xAA\xD7\x95\xD7\x9A \xD7\x94\xD7\xA2\xD7\xA8\xD7\x9A", /* חיפוש בתוך הערך */
        "3. \xD7\xA7\xD7\x99\xD7\xA9\xD7\x95\xD7\xA8\xD7\x99\xD7\x9D \xD7\x91\xD7\xA2\xD7\x9E\xD7\x95\xD7\x93",         /* קישורים בעמוד */
        "4. \xD7\xAA\xD7\x95\xD7\x9B\xD7\x9F \xD7\xA2\xD7\xA0\xD7\x99\xD7\x99\xD7\xA0\xD7\x99\xD7\x9D",                 /* תוכן עניינים */
        "5. \xD7\xA7\xD7\x93\xD7\x99\xD7\x9E\xD7\x94 \xD7\x91\xD7\x94\xD7\x99\xD7\xA1\xD7\x98\xD7\x95\xD7\xA8\xD7\x99\xD7\x94", /* קדימה בהיסטוריה */
        "6. \xD7\x94\xD7\x95\xD7\xA1\xD7\xA3 \xD7\x9C\xD7\xA1\xD7\x99\xD7\x9E\xD7\xA0\xD7\x99\xD7\x95\xD7\xAA",         /* הוסף לסימניות */
        "7. \xD7\xA6\xD7\xA4\xD7\x94 \xD7\x91\xD7\xA1\xD7\x99\xD7\x9E\xD7\xA0\xD7\x99\xD7\x95\xD7\xAA",                 /* צפה בסימניות */
        "8. \xD7\xA2\xD7\xA8\xD7\x9A \xD7\x90\xD7\xA7\xD7\xA8\xD7\x90\xD7\x99",                                         /* ערך אקראי */
        "9. \xD7\xA4\xD7\x95\xD7\xA0\xD7\x98\xD7\x99\xD7\x9D \xD7\x95\xD7\xAA\xD7\xA6\xD7\x95\xD7\x92\xD7\x94",         /* פונטים ותצוגה */
        "0. \xD7\x94\xD7\x97\xD7\x9C\xD7\xA3 \xD7\xA7\xD7\x95\xD7\x91\xD7\xA5 ZIM"                                      /* החלף קובץ ZIM */
    };
    int y = 34;
    int row_h = 24;
    int max_rows = (sh - 60) / row_h;
    int start = 0;
    int i;

    draw_header(th, sw, KX_ICON_SETTINGS, "\xD7\xAA\xD7\xA4\xD7\xA8\xD7\x99\xD7\x98 \xD7\xA7\xD7\x95\xD7\xA8\xD7\x90", NULL);
    if (app->menu_sel >= max_rows) start = app->menu_sel - max_rows + 1;
    for (i = start; i < 10 && (i - start) < max_rows; i++) {
        kx_bool sel = (i == app->menu_sel);
        kx_u16 bg = sel ? th->sel_bg : ((i & 1) ? th->surface : th->bg);
        kx_u16 fg = sel ? th->sel_fg : th->fg;
        pal_lcd_fill_rect(6, y, sw - 16, row_h - 1, bg);
        pal_lcd_draw_text_utf8(10, y + 3, sw - 24, 18, labels[i], -1,
                               fg, bg, PAL_FONT_RECOMMENDED, PAL_ALIGN_RIGHT, sel);
        y += row_h;
    }
    kx_ui_draw_scrollbar(sw - 5, 34, sh - 60, 10, max_rows, start, th->surface, th->heading_bar);
    draw_softkeys(th, sw, sh, "", "\xD7\x91\xD7\x97\xD7\xA8", "\xD7\x97\xD7\x96\xD7\x95\xD7\xA8");
}

static void render_message(const kiwix_app_t *app, const kx_theme_palette_t *th, int sw, int sh)
{
    draw_header(th, sw, KX_ICON_BOOK, app->msg_title, NULL);
    kx_ui_draw_card(12, 64, sw - 24, 100, th->surface, th->heading_bar);
    pal_lcd_draw_text_utf8(18, 86, sw - 36, 60, app->msg_body, -1,
                           th->fg, th->surface, PAL_FONT_RECOMMENDED, PAL_ALIGN_CENTER, KX_FALSE);
    draw_softkeys(th, sw, sh, "", "\xD7\x90\xD7\x99\xD7\xA9\xD7\x95\xD7\xA8", "\xD7\x97\xD7\x96\xD7\x95\xD7\xA8");
}

void kiwix_app_render(kiwix_app_t *app)
{
    int sw = KIWIX_SCREEN_W;
    int sh = KIWIX_SCREEN_H;
    const kx_theme_palette_t *th;

    if (!app) return;
    th = kx_get_theme(app->theme_id);
    pal_lcd_get_size(&sw, &sh);
    pal_lcd_fill_rect(0, 0, sw, sh, th->bg);

    switch (app->screen) {
    case KX_SCR_FILE_LIST:    render_file_list(app, th, sw, sh); break;
    case KX_SCR_HOME:         render_home(app, th, sw, sh); break;
    case KX_SCR_SEARCH:       render_search(app, th, sw, sh); break;
    case KX_SCR_READER:       render_reader(app, th, sw, sh); break;
    case KX_SCR_FIND_IN_PAGE: render_find_in_page(app, th, sw, sh); break;
    case KX_SCR_LINKS:        render_links(app, th, sw, sh); break;
    case KX_SCR_TOC:          render_toc(app, th, sw, sh); break;
    case KX_SCR_BOOKMARKS:    render_bookmarks(app, th, sw, sh); break;
    case KX_SCR_MENU:         render_menu(app, th, sw, sh); break;
    case KX_SCR_SETTINGS:     render_settings(app, th, sw, sh); break;
    case KX_SCR_MESSAGE:      render_message(app, th, sw, sh); break;
    }
    pal_lcd_flush();
}

/* ==================== INPUT HANDLING ==================== */

static void add_current_bookmark(kiwix_app_t *app)
{
    int i;
    if (!app->has_article) return;
    for (i = 0; i < app->bookmark_count; i++) {
        if (app->bookmarks[i].entry_idx == app->cur_ent.index) {
            show_message(app, KX_SCR_READER, "\xD7\xA1\xD7\x99\xD7\x9E\xD7\xA0\xD7\x99\xD7\x94", "\xD7\x9B\xD7\x91\xD7\xA8 \xD7\xA9\xD7\x9E\xD7\x95\xD7\xA8 \xD7\x91\xD7\xA1\xD7\x99\xD7\x9E\xD7\xA0\xD7\x99\xD7\x95\xD7\xAA");
            return;
        }
    }
    if (app->bookmark_count >= KIWIX_BOOKMARKS_MAX) {
        show_message(app, KX_SCR_READER, "\xD7\xA1\xD7\x99\xD7\x9E\xD7\xA0\xD7\x99\xD7\x94", "\xD7\xA8\xD7\xA9\xD7\x99\xD7\x9E\xD7\xAA \xD7\x94\xD7\xA1\xD7\x99\xD7\x9E\xD7\xA0\xD7\x99\xD7\x95\xD7\xAA \xD7\x9E\xD7\x9C\xD7\x90\xD7\x94");
        return;
    }
    app->bookmarks[app->bookmark_count].entry_idx = app->cur_ent.index;
    strncpy(app->bookmarks[app->bookmark_count].title,
            zim_dirent_display_title(&app->cur_ent),
            KIWIX_MAX_TITLE - 1);
    app->bookmarks[app->bookmark_count].title[KIWIX_MAX_TITLE - 1] = '\0';
    app->bookmark_count++;
    save_bookmarks(app);
    show_message(app, KX_SCR_READER, "\xD7\xA1\xD7\x99\xD7\x9E\xD7\xA0\xD7\x99\xD7\x94", "\xD7\xA0\xD7\xA9\xD7\x9E\xD7\xA8 \xD7\x91\xD7\x9B\xD7\xA8\xD7\x98\xD7\x99\xD7\xA1 \xD7\x94\xD7\x96\xD7\x99\xD7\x9B\xD7\xA8\xD7\x95\xD7\x9F");
}

static void jump_to_next_prev_link(kiwix_app_t *app, int dir)
{
    if (app->doc.link_count <= 0) return;

    /* First cycle within links on the currently focused line */
    if (app->cursor_line >= 0 && app->cursor_line < app->doc.line_count) {
        const html_line_t *ln = &app->doc.lines[app->cursor_line];
        if (ln->link_count > 1 && app->focused_link_idx >= ln->first_link) {
            int rel = app->focused_link_idx - ln->first_link;
            int next_rel = rel + dir;
            if (next_rel >= 0 && next_rel < (int)ln->link_count) {
                app->focused_link_idx = ln->first_link + next_rel;
                return;
            }
        }
    }

    /* Otherwise jump to nearest next/prev link line in document */
    {
        int i = app->cursor_line + dir;
        while (i >= 0 && i < app->doc.line_count) {
            if (app->doc.lines[i].link_count > 0) {
                scroll_to_line(app, i);
                if (dir < 0 && app->doc.lines[i].link_count > 1) {
                    app->focused_link_idx = app->doc.lines[i].first_link +
                                            app->doc.lines[i].link_count - 1;
                }
                return;
            }
            i += dir;
        }
    }
}

static void execute_menu_choice(kiwix_app_t *app, int idx)
{
    kx_u32 target = 0;

    switch (idx) {
    case 0:
        app->screen = KX_SCR_SEARCH;
        refresh_search(app);
        break;
    case 1:
        app->screen = KX_SCR_FIND_IN_PAGE;
        refresh_find_in_page(app);
        break;
    case 2:
        app->links_sel = 0;
        app->screen = KX_SCR_LINKS;
        break;
    case 3:
        app->toc_sel = 0;
        app->screen = KX_SCR_TOC;
        break;
    case 4:
        if (app->fwd_len > 0) {
            kx_history_item_t fwd = app->fwd_stack[--app->fwd_len];
            if (open_article_ex(app, fwd.entry_idx, NULL, HIST_FWD)) {
                int vis = reader_visible_lines(app);
                int max_s = (app->doc.line_count > vis) ? (app->doc.line_count - vis) : 0;
                app->scroll_line = (fwd.scroll_line <= max_s) ? fwd.scroll_line : max_s;
                if (app->scroll_line < 0) app->scroll_line = 0;
                scroll_to_line(app, fwd.cursor_line);
            }
        } else {
            show_message(app, KX_SCR_READER, "\xD7\x94\xD7\x99\xD7\xA1\xD7\x98\xD7\x95\xD7\xA8\xD7\x99\xD7\x94", "\xD7\x90\xD7\x99\xD7\x9F \xD7\xA2\xD7\x9E\xD7\x95\xD7\x93 \xD7\xA7\xD7\x93\xD7\x99\xD7\x9E\xD7\x94");
        }
        break;
    case 5:
        add_current_bookmark(app);
        break;
    case 6:
        app->bookmark_sel = 0;
        app->screen = KX_SCR_BOOKMARKS;
        break;
    case 7:
        if (zim_random_article(&app->zim, pal_get_ticks_ms(), &target)) {
            open_article_ex(app, target, NULL, HIST_NEW_NAV);
        } else {
            show_message(app, KX_SCR_READER, "\xD7\x90\xD7\xA7\xD7\xA8\xD7\x90\xD7\x99", "\xD7\x9C\xD7\x90 \xD7\xA0\xD7\x9E\xD7\xA6\xD7\x90 \xD7\xA2\xD7\xA8\xD7\x9A");
        }
        break;
    case 8:
        app->prev_screen = KX_SCR_READER;
        app->settings_sel = 0;
        app->screen = KX_SCR_SETTINGS;
        break;
    case 9:
        app->screen = KX_SCR_FILE_LIST;
        break;
    }
}

kx_bool kiwix_app_handle_key(kiwix_app_t *app, pal_key_t key, char ch)
{
    if (!app) return KX_FALSE;

    switch (app->screen) {
    case KX_SCR_MESSAGE:
        if (key == PAL_KEY_OK || key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) {
            app->screen = app->prev_screen;
        }
        return KX_TRUE;

    case KX_SCR_FILE_LIST:
        if (key == PAL_KEY_UP && app->file_sel > 0) app->file_sel--;
        else if (key == PAL_KEY_DOWN && app->file_sel + 1 < app->file_count) app->file_sel++;
        else if (key == PAL_KEY_OK && app->file_count > 0) open_selected_zim(app, app->file_sel);
        else if (key == PAL_KEY_SOFT_LEFT) kiwix_app_scan_files(app);
        else if (key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) return KX_FALSE;
        return KX_TRUE;

    case KX_SCR_HOME:
        if (key == PAL_KEY_UP && app->home_sel > 0) app->home_sel--;
        else if (key == PAL_KEY_DOWN && app->home_sel < 5) app->home_sel++;
        else if (key >= PAL_KEY_1 && key <= PAL_KEY_6) {
            app->home_sel = (int)(key - PAL_KEY_1);
            key = PAL_KEY_OK;
        } else if (key == PAL_KEY_SOFT_LEFT) {
            app->screen = KX_SCR_FILE_LIST;
            return KX_TRUE;
        } else if (key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) {
            app->screen = app->has_article ? KX_SCR_READER : KX_SCR_FILE_LIST;
            return KX_TRUE;
        }
        if (key == PAL_KEY_OK) {
            kx_u32 target = 0;
            if (app->home_sel == 0) {
                app->screen = KX_SCR_SEARCH;
                refresh_search(app);
            } else if (app->home_sel == 1) {
                if (zim_find_main_page(&app->zim, &target)) {
                    open_article_ex(app, target, NULL, app->has_article ? HIST_NEW_NAV : HIST_NONE);
                } else {
                    show_message(app, KX_SCR_HOME, "\xD7\xA2\xD7\x9E\xD7\x95\xD7\x93 \xD7\xA8\xD7\x90\xD7\xA9\xD7\x99", "\xD7\x90\xD7\x99\xD7\x9F \xD7\xA2\xD7\x9E\xD7\x95\xD7\x93 \xD7\xA8\xD7\x90\xD7\xA9\xD7\x99 \xD7\x91\xD7\xA7\xD7\x95\xD7\x91\xD7\xA5");
                }
            } else if (app->home_sel == 2) {
                if (zim_random_article(&app->zim, pal_get_ticks_ms(), &target)) {
                    open_article_ex(app, target, NULL, app->has_article ? HIST_NEW_NAV : HIST_NONE);
                } else {
                    show_message(app, KX_SCR_HOME, "\xD7\x90\xD7\xA7\xD7\xA8\xD7\x90\xD7\x99", "\xD7\x9C\xD7\x90 \xD7\xA0\xD7\x9E\xD7\xA6\xD7\x90 \xD7\xA2\xD7\xA8\xD7\x9A");
                }
            } else if (app->home_sel == 3) {
                app->bookmark_sel = 0;
                app->screen = KX_SCR_BOOKMARKS;
            } else if (app->home_sel == 4) {
                app->prev_screen = KX_SCR_HOME;
                app->settings_sel = 0;
                app->screen = KX_SCR_SETTINGS;
            } else if (app->home_sel == 5) {
                app->screen = KX_SCR_FILE_LIST;
            }
        }
        return KX_TRUE;

    case KX_SCR_SEARCH:
        if (app->search_input.len == 0 && app->recent_count > 0) {
            if (key == PAL_KEY_UP && app->hit_sel > 0) app->hit_sel--;
            else if (key == PAL_KEY_DOWN && app->hit_sel + 1 < app->recent_count) app->hit_sel++;
            else if (key == PAL_KEY_OK) {
                strncpy(app->search_input.buf, app->recent_searches[app->hit_sel],
                        sizeof(app->search_input.buf) - 1);
                app->search_input.len = (int)strlen(app->search_input.buf);
                refresh_search(app);
            } else if (key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) {
                app->screen = app->has_article ? KX_SCR_READER : KX_SCR_HOME;
            } else if (kx_keypad_handle_key(&app->search_input, key, ch, pal_get_ticks_ms())) {
                refresh_search(app);
            }
            return KX_TRUE;
        }
        if (key == PAL_KEY_UP) {
            if (app->hit_sel > 0) app->hit_sel--;
        } else if (key == PAL_KEY_DOWN) {
            if (app->hit_sel + 1 < app->hit_count) app->hit_sel++;
        } else if (key == PAL_KEY_OK) {
            if (app->hit_count > 0 && app->hit_sel < app->hit_count) {
                push_recent_search(app, app->search_input.buf);
                open_article_ex(app, app->hits[app->hit_sel].entry_idx, NULL, HIST_NEW_NAV);
            } else if (app->search_input.len > 0) {
                run_deep_title_search(app, KX_FALSE);
            }
        } else if (key == PAL_KEY_SOFT_LEFT) {
            run_deep_title_search(app, app->deep_search_mode);
        } else if (key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) {
            if (app->search_input.len > 0) {
                kx_keypad_handle_key(&app->search_input, PAL_KEY_HASH, 0, pal_get_ticks_ms());
                refresh_search(app);
            } else {
                app->screen = app->has_article ? KX_SCR_READER : KX_SCR_HOME;
            }
        } else {
            if (kx_keypad_handle_key(&app->search_input, key, ch, pal_get_ticks_ms())) {
                refresh_search(app);
            }
        }
        return KX_TRUE;

    case KX_SCR_FIND_IN_PAGE:
        if (key == PAL_KEY_OK) {
            if (app->find_count > 0) {
                app->find_banner_active = KX_TRUE;
                app->find_cur = 0;
                scroll_to_line(app, app->find_hits[0].line_idx);
            } else {
                app->find_banner_active = KX_FALSE;
            }
            app->screen = KX_SCR_READER;
        } else if (key == PAL_KEY_SOFT_LEFT) {
            kx_keypad_clear(&app->find_input);
            refresh_find_in_page(app);
        } else if (key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) {
            if (app->find_input.len > 0) {
                kx_keypad_handle_key(&app->find_input, PAL_KEY_HASH, 0, pal_get_ticks_ms());
                refresh_find_in_page(app);
            } else {
                app->find_banner_active = KX_FALSE;
                app->screen = KX_SCR_READER;
            }
        } else if (kx_keypad_handle_key(&app->find_input, key, ch, pal_get_ticks_ms())) {
            refresh_find_in_page(app);
        }
        return KX_TRUE;

    case KX_SCR_READER: {
        int vis = reader_visible_lines(app);
        int max_scroll = (app->doc.line_count > vis) ? (app->doc.line_count - vis) : 0;

        if (key == PAL_KEY_UP) {
            if (app->cursor_line > 0) scroll_to_line(app, app->cursor_line - 1);
        } else if (key == PAL_KEY_DOWN) {
            if (app->cursor_line + 1 < app->doc.line_count) scroll_to_line(app, app->cursor_line + 1);
        } else if (key == PAL_KEY_LEFT) {
            if (app->find_banner_active && app->find_count > 0) {
                app->find_cur = (app->find_cur + app->find_count - 1) % app->find_count;
                scroll_to_line(app, app->find_hits[app->find_cur].line_idx);
            } else {
                jump_to_next_prev_link(app, -1);
            }
        } else if (key == PAL_KEY_RIGHT) {
            if (app->find_banner_active && app->find_count > 0) {
                app->find_cur = (app->find_cur + 1) % app->find_count;
                scroll_to_line(app, app->find_hits[app->find_cur].line_idx);
            } else {
                jump_to_next_prev_link(app, +1);
            }
        } else if (key == PAL_KEY_STAR) {
            int step = (vis > 2) ? (vis - 1) : 1;
            app->scroll_line -= step;
            if (app->scroll_line < 0) app->scroll_line = 0;
            app->cursor_line = app->scroll_line;
            sync_focused_link_to_cursor(app);
        } else if (key == PAL_KEY_HASH) {
            int step = (vis > 2) ? (vis - 1) : 1;
            app->scroll_line += step;
            if (app->scroll_line > max_scroll) app->scroll_line = max_scroll;
            app->cursor_line = app->scroll_line;
            sync_focused_link_to_cursor(app);
        } else if (key == PAL_KEY_0) {
            scroll_to_line(app, 0);
        } else if (key == PAL_KEY_9) {
            if (app->doc.line_count > 0) scroll_to_line(app, app->doc.line_count - 1);
        } else if (key == PAL_KEY_1) {
            app->screen = KX_SCR_SEARCH;
            refresh_search(app);
        } else if (key == PAL_KEY_2) {
            app->links_sel = 0;
            app->screen = KX_SCR_LINKS;
        } else if (key == PAL_KEY_3) {
            add_current_bookmark(app);
        } else if (key == PAL_KEY_4) {
            app->toc_sel = 0;
            app->screen = KX_SCR_TOC;
        } else if (key == PAL_KEY_5) {
            app->screen = KX_SCR_FIND_IN_PAGE;
            refresh_find_in_page(app);
        } else if (key == PAL_KEY_6) {
            app->font_size = (pal_font_size_t)(((int)app->font_size + 1) % PAL_FONT_COUNT);
            save_config(app);
            rewrap_preserving_position(app);
        } else if (key == PAL_KEY_7) {
            kx_u32 rnd = 0;
            if (zim_random_article(&app->zim, pal_get_ticks_ms(), &rnd)) {
                open_article_ex(app, rnd, NULL, HIST_NEW_NAV);
            }
        } else if (key == PAL_KEY_8) {
            app->theme_id = (kx_theme_id_t)(((int)app->theme_id + 1) % 3);
            save_config(app);
        } else if (key == PAL_KEY_OK) {
            if (app->find_banner_active && app->find_count > 0) {
                app->find_cur = (app->find_cur + 1) % app->find_count;
                scroll_to_line(app, app->find_hits[app->find_cur].line_idx);
            } else if (app->focused_link_idx >= 0 && app->focused_link_idx < app->doc.link_count) {
                follow_raw_href(app, app->doc.links[app->focused_link_idx].href, KX_SCR_READER);
            }
        } else if (key == PAL_KEY_SOFT_LEFT) {
            app->menu_sel = 0;
            app->screen = KX_SCR_MENU;
        } else if (key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) {
            if (app->find_banner_active) {
                app->find_banner_active = KX_FALSE;
            } else if (app->back_len > 0) {
                kx_history_item_t prev = app->back_stack[--app->back_len];
                if (open_article_ex(app, prev.entry_idx, NULL, HIST_BACK)) {
                    int vis_b = reader_visible_lines(app);
                    int max_sb = (app->doc.line_count > vis_b) ? (app->doc.line_count - vis_b) : 0;
                    app->scroll_line = (prev.scroll_line <= max_sb) ? prev.scroll_line : max_sb;
                    if (app->scroll_line < 0) app->scroll_line = 0;
                    scroll_to_line(app, prev.cursor_line);
                }
            } else {
                app->screen = KX_SCR_HOME;
            }
        }
        return KX_TRUE;
    }

    case KX_SCR_LINKS:
        if (key == PAL_KEY_UP && app->links_sel > 0) app->links_sel--;
        else if (key == PAL_KEY_DOWN && app->links_sel + 1 < app->doc.link_count) app->links_sel++;
        else if (key == PAL_KEY_OK && app->doc.link_count > 0) {
            follow_raw_href(app, app->doc.links[app->links_sel].href, KX_SCR_LINKS);
        } else if (key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) {
            app->screen = KX_SCR_READER;
        }
        return KX_TRUE;

    case KX_SCR_TOC:
        if (key == PAL_KEY_UP && app->toc_sel > 0) app->toc_sel--;
        else if (key == PAL_KEY_DOWN && app->toc_sel + 1 < app->doc.heading_count) app->toc_sel++;
        else if (key == PAL_KEY_OK && app->doc.heading_count > 0) {
            scroll_to_line(app, app->doc.headings[app->toc_sel].line_idx);
            app->screen = KX_SCR_READER;
        } else if (key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) {
            app->screen = KX_SCR_READER;
        }
        return KX_TRUE;

    case KX_SCR_BOOKMARKS:
        if (key == PAL_KEY_UP && app->bookmark_sel > 0) app->bookmark_sel--;
        else if (key == PAL_KEY_DOWN && app->bookmark_sel + 1 < app->bookmark_count) app->bookmark_sel++;
        else if (key == PAL_KEY_HASH && app->bookmark_count > 0) {
            int i;
            for (i = app->bookmark_sel; i + 1 < app->bookmark_count; i++) {
                app->bookmarks[i] = app->bookmarks[i + 1];
            }
            app->bookmark_count--;
            if (app->bookmark_sel >= app->bookmark_count && app->bookmark_sel > 0) app->bookmark_sel--;
            save_bookmarks(app);
        } else if (key == PAL_KEY_OK && app->bookmark_count > 0) {
            open_article_ex(app, app->bookmarks[app->bookmark_sel].entry_idx, NULL, HIST_NEW_NAV);
        } else if (key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) {
            app->screen = app->has_article ? KX_SCR_READER : KX_SCR_HOME;
        }
        return KX_TRUE;

    case KX_SCR_SETTINGS:
        if (key == PAL_KEY_UP && app->settings_sel > 0) app->settings_sel--;
        else if (key == PAL_KEY_DOWN && app->settings_sel < 3) app->settings_sel++;
        else if (key == PAL_KEY_OK || key == PAL_KEY_LEFT || key == PAL_KEY_RIGHT) {
            int delta = (key == PAL_KEY_LEFT) ? -1 : 1;
            if (app->settings_sel == 0) {
                app->font_size = (pal_font_size_t)(((int)app->font_size + delta + PAL_FONT_COUNT) % PAL_FONT_COUNT);
                rewrap_preserving_position(app);
            } else if (app->settings_sel == 1) {
                app->line_spacing = (kx_spacing_id_t)(((int)app->line_spacing + delta + 3) % 3);
            } else if (app->settings_sel == 2) {
                app->theme_id = (kx_theme_id_t)(((int)app->theme_id + delta + 3) % 3);
            } else if (app->settings_sel == 3) {
                app->font_size = PAL_FONT_RECOMMENDED;
                app->line_spacing = KX_SPACE_RECOMMENDED;
                app->theme_id = KX_THEME_DAY;
                rewrap_preserving_position(app);
            }
            save_config(app);
        } else if (key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) {
            save_config(app);
            app->screen = app->prev_screen;
        }
        return KX_TRUE;

    case KX_SCR_MENU:
        if (key == PAL_KEY_UP && app->menu_sel > 0) app->menu_sel--;
        else if (key == PAL_KEY_DOWN && app->menu_sel < 9) app->menu_sel++;
        else if (key >= PAL_KEY_1 && key <= PAL_KEY_9) {
            execute_menu_choice(app, (int)(key - PAL_KEY_1));
        } else if (key == PAL_KEY_0) {
            execute_menu_choice(app, 9);
        } else if (key == PAL_KEY_OK) {
            execute_menu_choice(app, app->menu_sel);
        } else if (key == PAL_KEY_SOFT_RIGHT || key == PAL_KEY_BACK) {
            app->screen = KX_SCR_READER;
        }
        return KX_TRUE;
    }

    return KX_TRUE;
}
