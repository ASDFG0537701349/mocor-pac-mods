#include "zim_reader.h"
#include "utf8_hebrew.h"
#include <string.h>
#include <stdio.h>

static kx_bool read_header(zim_file_t *zim)
{
    kx_u8 hbuf[80];
    size_t got = 0;

    if (!split_file_read_at(&zim->sf, 0, hbuf, sizeof(hbuf), &got) || got != 80) {
        return KX_FALSE;
    }

    zim->hdr.magic           = kx_read_le32(hbuf + 0);
    zim->hdr.major_version   = kx_read_le16(hbuf + 4);
    zim->hdr.minor_version   = kx_read_le16(hbuf + 6);
    memcpy(zim->hdr.uuid, hbuf + 8, 16);
    zim->hdr.entry_count     = kx_read_le32(hbuf + 24);
    zim->hdr.cluster_count   = kx_read_le32(hbuf + 28);
    zim->hdr.url_ptr_pos     = kx_read_le64(hbuf + 32);
    zim->hdr.title_ptr_pos   = kx_read_le64(hbuf + 40);
    zim->hdr.cluster_ptr_pos = kx_read_le64(hbuf + 48);
    zim->hdr.mime_list_pos   = kx_read_le64(hbuf + 56);
    zim->hdr.main_page       = kx_read_le32(hbuf + 64);
    zim->hdr.layout_page     = kx_read_le32(hbuf + 68);
    zim->hdr.checksum_pos    = kx_read_le64(hbuf + 72);

    if (zim->hdr.magic != ZIM_MAGIC_NUMBER) return KX_FALSE;
    if (zim->hdr.major_version < 5 || zim->hdr.major_version > 6) return KX_FALSE;
    if (zim->hdr.mime_list_pos < 80) return KX_FALSE;
    return KX_TRUE;
}

static void read_mime_list(zim_file_t *zim)
{
    kx_u8 buf[1024];
    size_t got = 0;
    size_t pos = 0;

    zim->mime_count = 0;
    if (!split_file_read_at(&zim->sf, zim->hdr.mime_list_pos, buf, sizeof(buf), &got)) {
        return;
    }

    while (pos < got && zim->mime_count < KIWIX_MAX_MIMES) {
        size_t slen = 0;
        if (buf[pos] == '\0') break;
        while (pos + slen < got && buf[pos + slen] != '\0') slen++;
        if (pos + slen >= got) break;
        {
            size_t copy_len = (slen >= KIWIX_MAX_MIME_LEN) ? (KIWIX_MAX_MIME_LEN - 1) : slen;
            memcpy(zim->mimes[zim->mime_count], buf + pos, copy_len);
            zim->mimes[zim->mime_count][copy_len] = '\0';
            zim->mime_count++;
        }
        pos += slen + 1;
    }
}

static kx_bool get_cluster_offset(zim_file_t *zim,
                                  kx_u32 cluster_num,
                                  kx_u64 *out_off,
                                  kx_u64 *out_max_bytes)
{
    kx_u8 buf[16];
    size_t got = 0;
    kx_u64 ptr_off;
    kx_u64 next_off;

    if (cluster_num >= zim->hdr.cluster_count) return KX_FALSE;
    ptr_off = zim->hdr.cluster_ptr_pos + (kx_u64)cluster_num * 8;
    if (cluster_num + 1 < zim->hdr.cluster_count) {
        if (!split_file_read_at(&zim->sf, ptr_off, buf, 16, &got) || got != 16) {
            return KX_FALSE;
        }
        *out_off = kx_read_le64(buf);
        next_off = kx_read_le64(buf + 8);
    } else {
        if (!split_file_read_at(&zim->sf, ptr_off, buf, 8, &got) || got != 8) {
            return KX_FALSE;
        }
        *out_off = kx_read_le64(buf);
        next_off = (zim->hdr.checksum_pos > *out_off)
                       ? zim->hdr.checksum_pos
                       : split_file_total_size(&zim->sf);
    }
    if (out_max_bytes) {
        *out_max_bytes = (next_off > *out_off) ? (next_off - *out_off) : 0;
    }
    return KX_TRUE;
}

static int compare_ns_str(char a_ns, const char *a_str, char b_ns, const char *b_str)
{
    if ((unsigned char)a_ns != (unsigned char)b_ns) {
        return ((unsigned char)a_ns < (unsigned char)b_ns) ? -1 : 1;
    }
    return strcmp(a_str, b_str);
}

static int compare_ns_prefix(char a_ns, const char *a_str,
                             char p_ns, const char *prefix, size_t prefix_len)
{
    if ((unsigned char)a_ns != (unsigned char)p_ns) {
        return ((unsigned char)a_ns < (unsigned char)p_ns) ? -1 : 1;
    }
    return strncmp(a_str, prefix, prefix_len);
}

static void detect_title_index(zim_file_t *zim)
{
    kx_u32 idx = 0;
    zim_dirent_t ent;

    zim->has_title_index = KX_FALSE;
    zim->title_index_v1 = KX_FALSE;
    zim->title_index_off = 0;
    zim->title_index_count = 0;

    if (zim_find_by_path(zim, 'X', "listing/titleOrdered/v1", &idx)) {
        if (zim_resolve_redirect(zim, idx, &ent) && !ent.is_redirect && !ent.is_special) {
            kx_u64 cl_off = 0;
            kx_u64 cl_max = 0;
            kx_u8 comp_type = 0;
            kx_bool is_ext = KX_FALSE;
            if (get_cluster_offset(zim, ent.cluster_num, &cl_off, &cl_max) &&
                zim_cluster_inspect(&zim->sf, cl_off, &comp_type, &is_ext) == ZIM_DECOMP_OK &&
                (comp_type == ZIM_COMP_DEFAULT || comp_type == ZIM_COMP_NONE)) {
                kx_u64 bstart = 0;
                kx_u64 bend = 0;
                if (zim_cluster_uncompressed_blob_range(&zim->sf, cl_off, is_ext,
                                                        ent.blob_num, &bstart, &bend) == ZIM_DECOMP_OK) {
                    zim->has_title_index = KX_TRUE;
                    zim->title_index_v1 = KX_TRUE;
                    zim->title_index_off = cl_off + 1 + bstart;
                    zim->title_index_count = (kx_u32)((bend - bstart) / 4);
                    return;
                }
            }
        }
    }

    if (zim->hdr.title_ptr_pos >= 80 &&
        zim->hdr.title_ptr_pos < split_file_total_size(&zim->sf) &&
        zim->hdr.entry_count > 0) {
        zim->has_title_index = KX_TRUE;
        zim->title_index_v1 = KX_FALSE;
        zim->title_index_off = zim->hdr.title_ptr_pos;
        zim->title_index_count = zim->hdr.entry_count;
    }
}

kx_bool zim_open(zim_file_t *zim, const char *path)
{
    if (!zim || !path) return KX_FALSE;
    memset(zim, 0, sizeof(*zim));

    if (!split_file_open(&zim->sf, path)) return KX_FALSE;
    zim->decomp = zim_decomp_create();
    if (!zim->decomp) {
        split_file_close(&zim->sf);
        return KX_FALSE;
    }
    if (!read_header(zim)) {
        zim_close(zim);
        return KX_FALSE;
    }
    read_mime_list(zim);
    zim->is_open = KX_TRUE;

    detect_title_index(zim);

    if (!zim_read_metadata(zim, "Title", zim->meta_title, sizeof(zim->meta_title))) {
        const char *slash = strrchr(path, '/');
        const char *bslash = strrchr(path, '\\');
        const char *base = path;
        if (slash && (!bslash || slash > bslash)) base = slash + 1;
        else if (bslash) base = bslash + 1;
        strncpy(zim->meta_title, base, sizeof(zim->meta_title) - 1);
    }
    zim_read_metadata(zim, "Language", zim->meta_lang, sizeof(zim->meta_lang));
    zim_read_metadata(zim, "Description", zim->meta_desc, sizeof(zim->meta_desc));

    return KX_TRUE;
}

void zim_close(zim_file_t *zim)
{
    if (!zim) return;
    if (zim->decomp) {
        zim_decomp_destroy(zim->decomp);
        zim->decomp = NULL;
    }
    split_file_close(&zim->sf);
    zim->is_open = KX_FALSE;
}

const char *zim_get_mime_str(const zim_file_t *zim, kx_u16 mime_id)
{
    if (!zim || (int)mime_id >= zim->mime_count) return "";
    return zim->mimes[mime_id];
}

kx_bool zim_is_html_mime(const zim_file_t *zim, kx_u16 mime_id)
{
    const char *m = zim_get_mime_str(zim, mime_id);
    if (strncmp(m, "text/html", 9) == 0 ||
        strncmp(m, "text/plain", 10) == 0 ||
        strncmp(m, "application/xhtml", 17) == 0) {
        return KX_TRUE;
    }
    return KX_FALSE;
}

kx_bool zim_read_dirent(zim_file_t *zim, kx_u32 entry_idx, zim_dirent_t *out_ent)
{
    kx_u8 pbuf[8];
    kx_u8 dbuf[512];
    size_t got = 0;
    kx_u64 dir_off;
    size_t str_off;
    size_t url_len = 0;
    size_t title_len = 0;

    if (!zim || !out_ent || !zim->is_open || entry_idx >= zim->hdr.entry_count) {
        return KX_FALSE;
    }

    if (!split_file_read_at(&zim->sf,
                            zim->hdr.url_ptr_pos + (kx_u64)entry_idx * 8,
                            pbuf, 8, &got) || got != 8) {
        return KX_FALSE;
    }
    dir_off = kx_read_le64(pbuf);

    if (!split_file_read_at(&zim->sf, dir_off, dbuf, sizeof(dbuf), &got) || got < 14) {
        return KX_FALSE;
    }

    memset(out_ent, 0, sizeof(*out_ent));
    out_ent->index     = entry_idx;
    out_ent->mime_type = kx_read_le16(dbuf + 0);
    out_ent->param_len = dbuf[2];
    out_ent->ns        = (char)dbuf[3];
    out_ent->revision  = kx_read_le32(dbuf + 4);

    if (out_ent->mime_type == ZIM_MIME_REDIRECT) {
        out_ent->is_redirect = KX_TRUE;
        out_ent->redirect_idx = kx_read_le32(dbuf + 8);
        str_off = 12;
    } else if (out_ent->mime_type == ZIM_MIME_LINKTARGET ||
               out_ent->mime_type == ZIM_MIME_DELETED) {
        out_ent->is_special = KX_TRUE;
        str_off = 12;
    } else {
        if (got < 18) return KX_FALSE;
        out_ent->cluster_num = kx_read_le32(dbuf + 8);
        out_ent->blob_num    = kx_read_le32(dbuf + 12);
        str_off = 16;
    }

    while (str_off + url_len < got && dbuf[str_off + url_len] != '\0') url_len++;
    {
        size_t cpy = (url_len >= KIWIX_MAX_URL) ? (KIWIX_MAX_URL - 1) : url_len;
        memcpy(out_ent->url, dbuf + str_off, cpy);
        out_ent->url[cpy] = '\0';
    }
    str_off += url_len + 1;

    if (str_off < got) {
        while (str_off + title_len < got && dbuf[str_off + title_len] != '\0') title_len++;
        {
            size_t cpy = (title_len >= KIWIX_MAX_TITLE) ? (KIWIX_MAX_TITLE - 1) : title_len;
            memcpy(out_ent->title, dbuf + str_off, cpy);
            out_ent->title[cpy] = '\0';
        }
    }

    return KX_TRUE;
}

kx_bool zim_resolve_redirect(zim_file_t *zim, kx_u32 entry_idx, zim_dirent_t *out_ent)
{
    int hops = 0;
    kx_u32 cur = entry_idx;

    while (hops < 16) {
        if (!zim_read_dirent(zim, cur, out_ent)) return KX_FALSE;
        if (!out_ent->is_redirect) return KX_TRUE;
        if (out_ent->redirect_idx == cur || out_ent->redirect_idx >= zim->hdr.entry_count) {
            return KX_FALSE;
        }
        cur = out_ent->redirect_idx;
        hops++;
    }
    return KX_FALSE;
}

const char *zim_dirent_display_title(const zim_dirent_t *ent)
{
    if (!ent) return "";
    return (ent->title[0] != '\0') ? ent->title : ent->url;
}

kx_bool zim_find_by_path(zim_file_t *zim, char ns, const char *path, kx_u32 *out_idx)
{
    kx_u32 lo = 0;
    kx_u32 hi;

    if (!zim || !zim->is_open || !path || zim->hdr.entry_count == 0) return KX_FALSE;
    hi = zim->hdr.entry_count;

    while (lo < hi) {
        kx_u32 mid = lo + (hi - lo) / 2;
        zim_dirent_t ent;
        int cmp;

        if (!zim_read_dirent(zim, mid, &ent)) return KX_FALSE;
        cmp = compare_ns_str(ent.ns, ent.url, ns, path);
        if (cmp == 0) {
            if (out_idx) *out_idx = mid;
            return KX_TRUE;
        } else if (cmp < 0) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return KX_FALSE;
}

kx_bool zim_read_metadata(zim_file_t *zim, const char *key, char *out_buf, size_t cap)
{
    kx_u32 idx = 0;
    zim_dirent_t ent;
    size_t len = 0;

    if (!zim || !key || !out_buf || cap == 0) return KX_FALSE;
    out_buf[0] = '\0';
    if (!zim_find_by_path(zim, 'M', key, &idx)) return KX_FALSE;
    if (!zim_resolve_redirect(zim, idx, &ent) || ent.is_special) return KX_FALSE;
    if (zim_read_article(zim, &ent, out_buf, cap, &len, NULL) != ZIM_DECOMP_OK) return KX_FALSE;
    return len > 0 ? KX_TRUE : KX_FALSE;
}

kx_bool zim_find_main_page(zim_file_t *zim, kx_u32 *out_idx)
{
    kx_u32 idx = 0;
    zim_dirent_t ent;

    if (!zim || !zim->is_open) return KX_FALSE;
    if (zim->hdr.main_page != ZIM_NO_PAGE && zim->hdr.main_page < zim->hdr.entry_count) {
        if (zim_resolve_redirect(zim, zim->hdr.main_page, &ent) && !ent.is_special) {
            *out_idx = ent.index;
            return KX_TRUE;
        }
    }
    if (zim_find_by_path(zim, 'W', "mainPage", &idx)) {
        if (zim_resolve_redirect(zim, idx, &ent) && !ent.is_special) {
            *out_idx = ent.index;
            return KX_TRUE;
        }
    }
    if (zim_find_by_path(zim, 'C', "index.html", &idx) ||
        zim_find_by_path(zim, 'A', "index.html", &idx) ||
        zim_find_by_path(zim, 'C', "index", &idx) ||
        zim_find_by_path(zim, 'A', "index", &idx)) {
        if (zim_resolve_redirect(zim, idx, &ent) && !ent.is_special) {
            *out_idx = ent.index;
            return KX_TRUE;
        }
    }
    return KX_FALSE;
}

static kx_bool read_title_index_entry(zim_file_t *zim, kx_u32 pos, zim_dirent_t *out_ent)
{
    kx_u8 buf[4];
    size_t got = 0;
    kx_u32 entry_idx;

    if (!zim->has_title_index || pos >= zim->title_index_count) return KX_FALSE;
    if (!split_file_read_at(&zim->sf,
                            zim->title_index_off + (kx_u64)pos * 4,
                            buf, 4, &got) || got != 4) {
        return KX_FALSE;
    }
    entry_idx = kx_read_le32(buf);
    return zim_read_dirent(zim, entry_idx, out_ent);
}

kx_bool zim_random_article(zim_file_t *zim, kx_u32 seed, kx_u32 *out_idx)
{
    kx_u32 tries;
    kx_u32 rng = seed ? seed : 0x13572468u;
    kx_u32 pool;

    if (!zim || !zim->is_open || !out_idx) return KX_FALSE;
    pool = zim->has_title_index ? zim->title_index_count : zim->hdr.entry_count;
    if (pool == 0) return KX_FALSE;

    for (tries = 0; tries < 48; tries++) {
        kx_u32 pos;
        zim_dirent_t ent;
        zim_dirent_t res;

        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        pos = rng % pool;

        if (zim->has_title_index) {
            if (!read_title_index_entry(zim, pos, &ent)) continue;
        } else {
            if (!zim_read_dirent(zim, pos, &ent)) continue;
        }
        if (ent.is_special) continue;
        if (!zim_resolve_redirect(zim, ent.index, &res) || res.is_special) continue;
        if ((res.ns == 'C' || res.ns == 'A') && zim_is_html_mime(zim, res.mime_type)) {
            *out_idx = res.index;
            return KX_TRUE;
        }
    }
    return KX_FALSE;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void url_decode_str(const char *src, char *dst, size_t cap)
{
    size_t i = 0;
    size_t o = 0;

    while (src[i] != '\0' && o + 1 < cap) {
        if (src[i] == '%' && src[i + 1] != '\0' && src[i + 2] != '\0') {
            int hi = hex_val(src[i + 1]);
            int lo = hex_val(src[i + 2]);
            if (hi >= 0 && lo >= 0) {
                dst[o++] = (char)((hi << 4) | lo);
                i += 3;
                continue;
            }
        }
        dst[o++] = src[i++];
    }
    dst[o] = '\0';
}

static void split_href_parts(const char *raw_href,
                             char *out_path, size_t path_cap,
                             char *out_frag, size_t frag_cap)
{
    char raw_path[KIWIX_MAX_URL];
    const char *hash = strchr(raw_href, '#');
    const char *q = strchr(raw_href, '?');
    const char *cut = NULL;
    size_t plen;

    out_path[0] = '\0';
    if (out_frag && frag_cap > 0) out_frag[0] = '\0';

    if (hash && (!q || hash < q)) cut = hash;
    else if (q) cut = q;

    plen = cut ? (size_t)(cut - raw_href) : strlen(raw_href);
    if (plen >= sizeof(raw_path)) plen = sizeof(raw_path) - 1;
    memcpy(raw_path, raw_href, plen);
    raw_path[plen] = '\0';
    url_decode_str(raw_path, out_path, path_cap);

    if (hash && out_frag && frag_cap > 0) {
        url_decode_str(hash + 1, out_frag, frag_cap);
    }
}

static void normalize_rel_path(const char *base_dir, const char *rel, char *out, size_t cap)
{
    char combined[KIWIX_MAX_URL * 2];
    const char *segs[32];
    int seg_lens[32];
    int seg_cnt = 0;
    const char *p;
    size_t o = 0;
    int i;

    if (rel[0] == '/') {
        strncpy(combined, rel + 1, sizeof(combined) - 1);
        combined[sizeof(combined) - 1] = '\0';
    } else if (base_dir && base_dir[0] != '\0') {
        snprintf(combined, sizeof(combined), "%s/%s", base_dir, rel);
    } else {
        strncpy(combined, rel, sizeof(combined) - 1);
        combined[sizeof(combined) - 1] = '\0';
    }

    p = combined;
    while (*p != '\0') {
        const char *slash;
        int len;
        while (*p == '/') p++;
        if (*p == '\0') break;
        slash = strchr(p, '/');
        len = slash ? (int)(slash - p) : (int)strlen(p);

        if (len == 1 && p[0] == '.') {
            /* skip */
        } else if (len == 2 && p[0] == '.' && p[1] == '.') {
            if (seg_cnt > 0) seg_cnt--;
        } else if (seg_cnt < 32) {
            segs[seg_cnt] = p;
            seg_lens[seg_cnt] = len;
            seg_cnt++;
        }
        p += len;
    }

    for (i = 0; i < seg_cnt; i++) {
        size_t sl = (size_t)seg_lens[i];
        if (i > 0 && o + 1 < cap) out[o++] = '/';
        if (o + sl >= cap) sl = cap - o - 1;
        memcpy(out + o, segs[i], sl);
        o += sl;
    }
    out[o] = '\0';
}

static kx_bool find_path_with_space_fallback(zim_file_t *zim, char ns,
                                             const char *path, kx_u32 *out_idx)
{
    char alt[KIWIX_MAX_URL];
    size_t i;

    if (zim_find_by_path(zim, ns, path, out_idx)) return KX_TRUE;

    /* Try toggling spaces <-> underscores (common in MediaWiki ZIMs) */
    strncpy(alt, path, sizeof(alt) - 1);
    alt[sizeof(alt) - 1] = '\0';
    for (i = 0; alt[i] != '\0'; i++) {
        if (alt[i] == ' ') alt[i] = '_';
        else if (alt[i] == '_') alt[i] = ' ';
    }
    if (strcmp(alt, path) != 0 && zim_find_by_path(zim, ns, alt, out_idx)) {
        return KX_TRUE;
    }
    return KX_FALSE;
}

zim_href_res_t zim_resolve_href_ex(zim_file_t *zim,
                                   char cur_ns,
                                   const char *cur_url,
                                   const char *raw_href,
                                   kx_u32 *out_idx,
                                   char *out_fragment,
                                   size_t frag_cap)
{
    char decoded[KIWIX_MAX_URL];
    char dir_buf[KIWIX_MAX_URL];
    char cand[KIWIX_MAX_URL];
    const char *last_slash;
    kx_u32 idx = 0;

    if (out_fragment && frag_cap > 0) out_fragment[0] = '\0';
    if (!zim || !raw_href || raw_href[0] == '\0') return ZIM_HREF_NOT_FOUND;

    if (strncmp(raw_href, "http://", 7) == 0 ||
        strncmp(raw_href, "https://", 8) == 0 ||
        strncmp(raw_href, "mailto:", 7) == 0 ||
        strncmp(raw_href, "javascript:", 11) == 0) {
        return ZIM_HREF_NOT_FOUND;
    }

    split_href_parts(raw_href, decoded, sizeof(decoded), out_fragment, frag_cap);

    /* Same-page #section link */
    if (decoded[0] == '\0') {
        return (out_fragment && out_fragment[0] != '\0') ? ZIM_HREF_SAME_PAGE : ZIM_HREF_NOT_FOUND;
    }

    /* Explicit namespace prefix (/A/Foo, ../A/Foo, C/Foo) */
    {
        const char *p = decoded;
        while (strncmp(p, "../", 3) == 0) p += 3;
        if (p[0] == '/') p++;
        if ((p[0] == 'A' || p[0] == 'C' || p[0] == 'W') && p[1] == '/') {
            if (find_path_with_space_fallback(zim, p[0], p + 2, &idx)) {
                zim_dirent_t r;
                if (zim_resolve_redirect(zim, idx, &r)) {
                    *out_idx = r.index;
                    return ZIM_HREF_ARTICLE;
                }
            }
        }
    }

    dir_buf[0] = '\0';
    if (cur_url) {
        last_slash = strrchr(cur_url, '/');
        if (last_slash) {
            size_t dlen = (size_t)(last_slash - cur_url);
            if (dlen >= sizeof(dir_buf)) dlen = sizeof(dir_buf) - 1;
            memcpy(dir_buf, cur_url, dlen);
            dir_buf[dlen] = '\0';
        }
    }

    /* Relative to current article's directory */
    normalize_rel_path(dir_buf, decoded, cand, sizeof(cand));
    if (find_path_with_space_fallback(zim, cur_ns, cand, &idx)) {
        zim_dirent_t r;
        if (zim_resolve_redirect(zim, idx, &r)) {
            *out_idx = r.index;
            return ZIM_HREF_ARTICLE;
        }
    }

    /* Root of current namespace or alternate content namespace */
    normalize_rel_path("", decoded, cand, sizeof(cand));
    {
        char ns_list[2];
        int n;
        ns_list[0] = cur_ns;
        ns_list[1] = (cur_ns == 'C') ? 'A' : 'C';

        for (n = 0; n < 2; n++) {
            if (find_path_with_space_fallback(zim, ns_list[n], cand, &idx)) {
                zim_dirent_t r;
                if (zim_resolve_redirect(zim, idx, &r)) {
                    *out_idx = r.index;
                    return ZIM_HREF_ARTICLE;
                }
            }
        }
    }

    return ZIM_HREF_NOT_FOUND;
}

static int add_hit_unique(zim_file_t *zim, const zim_dirent_t *ent,
                          zim_search_hit_t *out_hits, int cur_count, int max_hits)
{
    int i;
    const char *t;
    if (ent->is_special || cur_count >= max_hits) return cur_count;
    if (!ent->is_redirect && !zim_is_html_mime(zim, ent->mime_type)) return cur_count;
    for (i = 0; i < cur_count; i++) {
        if (out_hits[i].entry_idx == ent->index) return cur_count;
    }
    t = zim_dirent_display_title(ent);
    out_hits[cur_count].entry_idx = ent->index;
    out_hits[cur_count].ns = ent->ns;
    strncpy(out_hits[cur_count].title, t, KIWIX_MAX_TITLE - 1);
    out_hits[cur_count].title[KIWIX_MAX_TITLE - 1] = '\0';
    strncpy(out_hits[cur_count].url, ent->url, KIWIX_MAX_URL - 1);
    out_hits[cur_count].url[KIWIX_MAX_URL - 1] = '\0';
    return cur_count + 1;
}

static int search_ns_prefix_once(zim_file_t *zim,
                                 char target_ns,
                                 const char *prefix,
                                 zim_search_hit_t *out_hits,
                                 int cur_count,
                                 int max_hits)
{
    kx_u32 lo = 0;
    kx_u32 hi;
    size_t plen = strlen(prefix);
    kx_u32 scan;
    kx_bool use_title_idx = zim->has_title_index;

    if (plen == 0) return cur_count;
    hi = use_title_idx ? zim->title_index_count : zim->hdr.entry_count;
    if (hi == 0) return cur_count;

    while (lo < hi) {
        kx_u32 mid = lo + (hi - lo) / 2;
        zim_dirent_t ent;
        const char *key_str;
        int cmp;

        if (use_title_idx) {
            if (!read_title_index_entry(zim, mid, &ent)) break;
            key_str = zim_dirent_display_title(&ent);
        } else {
            if (!zim_read_dirent(zim, mid, &ent)) break;
            key_str = ent.url;
        }
        cmp = compare_ns_str(ent.ns, key_str, target_ns, prefix);
        if (cmp < 0) lo = mid + 1;
        else hi = mid;
    }

    {
        kx_u32 limit = use_title_idx ? zim->title_index_count : zim->hdr.entry_count;
        for (scan = lo; scan < limit && cur_count < max_hits; scan++) {
            zim_dirent_t ent;
            const char *key_str;
            if (use_title_idx) {
                if (!read_title_index_entry(zim, scan, &ent)) break;
                key_str = zim_dirent_display_title(&ent);
            } else {
                if (!zim_read_dirent(zim, scan, &ent)) break;
                key_str = ent.url;
            }
            if (compare_ns_prefix(ent.ns, key_str, target_ns, prefix, plen) != 0) {
                break;
            }
            cur_count = add_hit_unique(zim, &ent, out_hits, cur_count, max_hits);
        }
    }

    return cur_count;
}

int zim_search_prefix(zim_file_t *zim,
                      const char *query_utf8,
                      zim_search_hit_t *out_hits,
                      int max_hits)
{
    int count = 0;
    char cap_query[KIWIX_MAX_TITLE];
    char ns_order[2];
    int n;

    if (!zim || !zim->is_open || !query_utf8 || !out_hits || max_hits <= 0) {
        return 0;
    }

    if (zim->hdr.major_version >= 6) {
        ns_order[0] = 'C';
        ns_order[1] = 'A';
    } else {
        ns_order[0] = 'A';
        ns_order[1] = 'C';
    }

    for (n = 0; n < 2 && count < max_hits; n++) {
        count = search_ns_prefix_once(zim, ns_order[n], query_utf8,
                                      out_hits, count, max_hits);
    }

    if (query_utf8[0] >= 'a' && query_utf8[0] <= 'z' && count < max_hits) {
        strncpy(cap_query, query_utf8, sizeof(cap_query) - 1);
        cap_query[sizeof(cap_query) - 1] = '\0';
        cap_query[0] = (char)(cap_query[0] - ('a' - 'A'));
        for (n = 0; n < 2 && count < max_hits; n++) {
            count = search_ns_prefix_once(zim, ns_order[n], cap_query,
                                          out_hits, count, max_hits);
        }
    }

    return count;
}

int zim_search_title_contains(zim_file_t *zim,
                              const char *query_utf8,
                              kx_u32 start_pos,
                              kx_u32 max_scan,
                              zim_search_hit_t *out_hits,
                              int max_hits,
                              kx_u32 *out_next_pos)
{
    kx_u32 total;
    kx_u32 pos;
    kx_u32 scanned = 0;
    int qlen;
    int count = 0;
    kx_u32 id_batch[256]; /* 1 KB buffered batch of entry indices */

    if (out_next_pos) *out_next_pos = start_pos;
    if (!zim || !zim->is_open || !query_utf8 || !out_hits || max_hits <= 0) return 0;
    qlen = (int)strlen(query_utf8);
    if (qlen <= 0) return 0;

    total = zim->has_title_index ? zim->title_index_count : zim->hdr.entry_count;
    pos = start_pos;

    while (pos < total && scanned < max_scan && count < max_hits) {
        kx_u32 batch_n = total - pos;
        kx_u32 i;
        if (batch_n > 256) batch_n = 256;
        if (scanned + batch_n > max_scan) batch_n = max_scan - scanned;

        if (zim->has_title_index) {
            kx_u8 raw[256 * 4];
            size_t got = 0;
            if (!split_file_read_at(&zim->sf,
                                    zim->title_index_off + (kx_u64)pos * 4,
                                    raw, (size_t)batch_n * 4, &got) || got < 4) {
                break;
            }
            batch_n = (kx_u32)(got / 4);
            for (i = 0; i < batch_n; i++) {
                id_batch[i] = kx_read_le32(raw + i * 4);
            }
        } else {
            for (i = 0; i < batch_n; i++) {
                id_batch[i] = pos + i;
            }
        }

        for (i = 0; i < batch_n && count < max_hits; i++) {
            zim_dirent_t ent;
            const char *t;
            if (!zim_read_dirent(zim, id_batch[i], &ent)) continue;
            if (ent.ns != 'C' && ent.ns != 'A') continue;
            t = zim_dirent_display_title(&ent);
            if (kx_utf8_find_ci(t, (int)strlen(t), query_utf8, qlen, 0) >= 0) {
                count = add_hit_unique(zim, &ent, out_hits, count, max_hits);
            }
        }

        pos += batch_n;
        scanned += batch_n;
    }

    if (out_next_pos) *out_next_pos = pos;
    return count;
}

zim_decomp_err_t zim_read_article(zim_file_t *zim,
                                  const zim_dirent_t *ent,
                                  char *out_buf,
                                  size_t max_out,
                                  size_t *out_len,
                                  kx_bool *out_truncated)
{
    kx_u64 cl_off = 0;
    kx_u64 cl_max = 0;

    if (out_len) *out_len = 0;
    if (out_truncated) *out_truncated = KX_FALSE;
    if (!zim || !zim->is_open || !ent) return ZIM_DECOMP_ERR_IO;
    if (!get_cluster_offset(zim, ent->cluster_num, &cl_off, &cl_max)) {
        return ZIM_DECOMP_ERR_BAD_BLOB;
    }
    return zim_cluster_read_blob(zim->decomp, &zim->sf, cl_off, cl_max,
                                 ent->blob_num, out_buf, max_out,
                                 out_len, out_truncated);
}
