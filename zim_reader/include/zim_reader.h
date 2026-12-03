#ifndef ZIM_READER_H
#define ZIM_READER_H

#include "kiwix_types.h"
#include "kiwix_config.h"
#include "split_file.h"
#include "zim_decompress.h"

#define ZIM_MAGIC_NUMBER 0x044D495Au /* 'Z' 'I' 'M' 0x04 in little-endian */
#define ZIM_MIME_REDIRECT   0xFFFFu
#define ZIM_MIME_LINKTARGET 0xFFFEu
#define ZIM_MIME_DELETED    0xFFFDu
#define ZIM_NO_PAGE         0xFFFFFFFFu

typedef struct {
    kx_u32 magic;
    kx_u16 major_version;
    kx_u16 minor_version;
    kx_u8  uuid[16];
    kx_u32 entry_count;
    kx_u32 cluster_count;
    kx_u64 url_ptr_pos;
    kx_u64 title_ptr_pos;
    kx_u64 cluster_ptr_pos;
    kx_u64 mime_list_pos;
    kx_u32 main_page;
    kx_u32 layout_page;
    kx_u64 checksum_pos;
} zim_header_t;

typedef struct {
    kx_u32  index;
    kx_u16  mime_type;
    kx_u8   param_len;
    char    ns;
    kx_u32  revision;
    kx_bool is_redirect;
    kx_bool is_special;
    kx_u32  redirect_idx;
    kx_u32  cluster_num;
    kx_u32  blob_num;
    char    url[KIWIX_MAX_URL];
    char    title[KIWIX_MAX_TITLE];
} zim_dirent_t;

typedef struct {
    kx_u32 entry_idx;
    char   ns;
    char   title[KIWIX_MAX_TITLE];
    char   url[KIWIX_MAX_URL];
} zim_search_hit_t;

typedef enum {
    ZIM_HREF_NOT_FOUND = 0,
    ZIM_HREF_ARTICLE   = 1,
    ZIM_HREF_SAME_PAGE = 2
} zim_href_res_t;

typedef struct {
    split_file_t      sf;
    zim_decomp_ctx_t *decomp;
    zim_header_t      hdr;
    kx_bool           is_open;

    char              mimes[KIWIX_MAX_MIMES][KIWIX_MAX_MIME_LEN];
    int               mime_count;

    kx_bool           has_title_index;
    kx_bool           title_index_v1;
    kx_u64            title_index_off;
    kx_u32            title_index_count;

    char              meta_title[KIWIX_MAX_TITLE];
    char              meta_lang[32];
    char              meta_desc[256];
} zim_file_t;

kx_bool zim_open(zim_file_t *zim, const char *path);
void    zim_close(zim_file_t *zim);

const char *zim_get_mime_str(const zim_file_t *zim, kx_u16 mime_id);
kx_bool     zim_is_html_mime(const zim_file_t *zim, kx_u16 mime_id);
kx_bool     zim_read_metadata(zim_file_t *zim, const char *key, char *out_buf, size_t cap);

kx_bool zim_read_dirent(zim_file_t *zim, kx_u32 entry_idx, zim_dirent_t *out_ent);
kx_bool zim_resolve_redirect(zim_file_t *zim, kx_u32 entry_idx, zim_dirent_t *out_ent);
const char *zim_dirent_display_title(const zim_dirent_t *ent);

kx_bool zim_find_by_path(zim_file_t *zim, char ns, const char *path, kx_u32 *out_idx);
kx_bool zim_find_main_page(zim_file_t *zim, kx_u32 *out_idx);
kx_bool zim_random_article(zim_file_t *zim, kx_u32 seed, kx_u32 *out_idx);

/* Resolves href including #anchor fragments & _ / space fallbacks */
zim_href_res_t zim_resolve_href_ex(zim_file_t *zim,
                                   char cur_ns,
                                   const char *cur_url,
                                   const char *raw_href,
                                   kx_u32 *out_idx,
                                   char *out_fragment,
                                   size_t frag_cap);

/* Fast O(log N) prefix search */
int zim_search_prefix(zim_file_t *zim,
                      const char *query_utf8,
                      zim_search_hit_t *out_hits,
                      int max_hits);

/* Bounded streaming substring search across title index (for mid-title words) */
int zim_search_title_contains(zim_file_t *zim,
                              const char *query_utf8,
                              kx_u32 start_pos,
                              kx_u32 max_scan,
                              zim_search_hit_t *out_hits,
                              int max_hits,
                              kx_u32 *out_next_pos);

zim_decomp_err_t zim_read_article(zim_file_t *zim,
                                  const zim_dirent_t *ent,
                                  char *out_buf,
                                  size_t max_out,
                                  size_t *out_len,
                                  kx_bool *out_truncated);

#endif /* ZIM_READER_H */
