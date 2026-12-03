#include "split_file.h"
#include <string.h>

kx_u16 kx_read_le16(const kx_u8 *p)
{
    return (kx_u16)((kx_u16)p[0] | ((kx_u16)p[1] << 8));
}

kx_u32 kx_read_le32(const kx_u8 *p)
{
    return ((kx_u32)p[0]) |
           ((kx_u32)p[1] << 8) |
           ((kx_u32)p[2] << 16) |
           ((kx_u32)p[3] << 24);
}

kx_u64 kx_read_le64(const kx_u8 *p)
{
    kx_u64 lo = (kx_u64)kx_read_le32(p);
    kx_u64 hi = (kx_u64)kx_read_le32(p + 4);
    return lo | (hi << 32);
}

static kx_bool is_split_suffix_aa(const char *path, size_t *out_base_len)
{
    size_t len;
    if (!path) {
        return KX_FALSE;
    }
    len = strlen(path);
    if (len < 6) {
        return KX_FALSE;
    }
    /* Match ".zimaa" (case-insensitive on .zim) */
    if (path[len - 6] == '.' &&
        (path[len - 5] == 'z' || path[len - 5] == 'Z') &&
        (path[len - 4] == 'i' || path[len - 4] == 'I') &&
        (path[len - 3] == 'm' || path[len - 3] == 'M') &&
        (path[len - 2] == 'a' || path[len - 2] == 'A') &&
        (path[len - 1] == 'a' || path[len - 1] == 'A')) {
        *out_base_len = len - 2; /* Points right before "aa" */
        return KX_TRUE;
    }
    return KX_FALSE;
}

static void make_split_name(char *dst,
                            size_t dst_cap,
                            const char *base_path,
                            size_t base_len,
                            int part_idx,
                            kx_bool uppercase_suffix)
{
    char c1;
    char c2;
    size_t copy_len = base_len;

    if (copy_len + 3 > dst_cap) {
        copy_len = dst_cap - 3;
    }
    memcpy(dst, base_path, copy_len);
    c1 = (char)((uppercase_suffix ? 'A' : 'a') + (part_idx / 26));
    c2 = (char)((uppercase_suffix ? 'A' : 'a') + (part_idx % 26));
    dst[copy_len]     = c1;
    dst[copy_len + 1] = c2;
    dst[copy_len + 2] = '\0';
}

static kx_bool ensure_part_open(split_file_t *sf, int part_idx)
{
    if (part_idx < 0 || part_idx >= sf->part_count) {
        return KX_FALSE;
    }
    if (sf->active_part == part_idx && sf->active_fp != NULL) {
        return KX_TRUE;
    }
    if (sf->active_fp != NULL) {
        pal_fclose(sf->active_fp);
        sf->active_fp = NULL;
        sf->active_part = -1;
    }
    sf->active_fp = pal_fopen_read(sf->parts[part_idx].path);
    if (!sf->active_fp) {
        return KX_FALSE;
    }
    sf->active_part = part_idx;
    return KX_TRUE;
}

static int find_part_for_offset(const split_file_t *sf, kx_u64 offset)
{
    int lo = 0;
    int hi = sf->part_count - 1;

    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        kx_u64 s = sf->parts[mid].start_offset;
        kx_u64 e = s + sf->parts[mid].size;
        if (offset < s) {
            hi = mid - 1;
        } else if (offset >= e) {
            lo = mid + 1;
        } else {
            return mid;
        }
    }
    return -1;
}

kx_bool split_file_open(split_file_t *sf, const char *first_path)
{
    size_t base_len = 0;
    kx_bool is_split;
    kx_bool upper = KX_FALSE;
    kx_u64 running = 0;
    int idx;

    if (!sf || !first_path) {
        return KX_FALSE;
    }
    memset(sf, 0, sizeof(*sf));
    sf->active_part = -1;

    is_split = is_split_suffix_aa(first_path, &base_len);
    if (!is_split) {
        pal_file_t *fp = pal_fopen_read(first_path);
        if (!fp) {
            return KX_FALSE;
        }
        strncpy(sf->parts[0].path, first_path, KIWIX_MAX_PATH - 1);
        sf->parts[0].path[KIWIX_MAX_PATH - 1] = '\0';
        sf->parts[0].start_offset = 0;
        sf->parts[0].size = pal_fsize64(fp);
        sf->part_count = 1;
        sf->total_size = sf->parts[0].size;
        sf->active_part = 0;
        sf->active_fp = fp;
        return sf->total_size > 0 ? KX_TRUE : KX_FALSE;
    }

    if (first_path[base_len] == 'A') {
        upper = KX_TRUE;
    }

    for (idx = 0; idx < KIWIX_MAX_SPLIT_PARTS; idx++) {
        char candidate[KIWIX_MAX_PATH];
        pal_file_t *fp;
        kx_u64 sz;

        make_split_name(candidate, sizeof(candidate),
                        first_path, base_len, idx, upper);
        fp = pal_fopen_read(candidate);
        if (!fp && idx > 0) {
            /* Also try opposite case for FAT32 compatibility */
            make_split_name(candidate, sizeof(candidate),
                            first_path, base_len, idx, !upper);
            fp = pal_fopen_read(candidate);
        }
        if (!fp) {
            break;
        }
        sz = pal_fsize64(fp);
        pal_fclose(fp);
        if (sz == 0) {
            break;
        }
        strncpy(sf->parts[idx].path, candidate, KIWIX_MAX_PATH - 1);
        sf->parts[idx].path[KIWIX_MAX_PATH - 1] = '\0';
        sf->parts[idx].start_offset = running;
        sf->parts[idx].size = sz;
        running += sz;
        sf->part_count++;
    }

    sf->total_size = running;
    return sf->part_count > 0 ? KX_TRUE : KX_FALSE;
}

void split_file_close(split_file_t *sf)
{
    if (!sf) {
        return;
    }
    if (sf->active_fp) {
        pal_fclose(sf->active_fp);
        sf->active_fp = NULL;
    }
    sf->active_part = -1;
    sf->part_count = 0;
    sf->total_size = 0;
}

kx_bool split_file_read_at(split_file_t *sf,
                           kx_u64 offset,
                           void *out_buf,
                           size_t len,
                           size_t *out_read)
{
    kx_u8 *dst = (kx_u8 *)out_buf;
    size_t total_read = 0;

    if (out_read) {
        *out_read = 0;
    }
    if (!sf || !out_buf || offset >= sf->total_size) {
        return KX_FALSE;
    }
    if (offset + (kx_u64)len > sf->total_size) {
        len = (size_t)(sf->total_size - offset);
    }

    while (total_read < len) {
        int part_idx = find_part_for_offset(sf, offset);
        kx_u64 rel_off;
        kx_u64 part_rem;
        size_t to_read;
        size_t got;

        if (part_idx < 0 || !ensure_part_open(sf, part_idx)) {
            return total_read > 0 ? KX_TRUE : KX_FALSE;
        }

        rel_off = offset - sf->parts[part_idx].start_offset;
        part_rem = sf->parts[part_idx].size - rel_off;
        to_read = len - total_read;
        if ((kx_u64)to_read > part_rem) {
            to_read = (size_t)part_rem;
        }

        if (!pal_fseek64(sf->active_fp, rel_off)) {
            return total_read > 0 ? KX_TRUE : KX_FALSE;
        }
        got = pal_fread(sf->active_fp, dst + total_read, to_read);
        if (got == 0) {
            break;
        }
        total_read += got;
        offset += (kx_u64)got;
        if (got < to_read) {
            break;
        }
    }

    if (out_read) {
        *out_read = total_read;
    }
    return total_read > 0 ? KX_TRUE : KX_FALSE;
}

kx_u64 split_file_total_size(const split_file_t *sf)
{
    return sf ? sf->total_size : 0;
}

int split_file_part_count(const split_file_t *sf)
{
    return sf ? sf->part_count : 0;
}
