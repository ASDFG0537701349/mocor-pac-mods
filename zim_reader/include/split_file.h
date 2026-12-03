#ifndef SPLIT_FILE_H
#define SPLIT_FILE_H

#include "kiwix_types.h"
#include "kiwix_config.h"
#include "pal.h"

/*
 * Transparent Split ZIM File Reader
 * ---------------------------------
 * MicroSD cards on UNIWA V2000 / Mocor typically use FAT32 (4 GB max file size).
 * Heavy Wikipedia / Hamichlol ZIM archives are split as:
 *   archive.zimaa, archive.zimab, ..., archive.zimaz, archive.zimba, ...
 *
 * This module opens single .zim files or multi-part .zimaa sequences seamlessly
 * while keeping at most ONE file handle open at a time (crucial for Mocor SFS).
 */

typedef struct {
    char   path[KIWIX_MAX_PATH];
    kx_u64 start_offset;
    kx_u64 size;
} split_part_t;

typedef struct {
    split_part_t parts[KIWIX_MAX_SPLIT_PARTS];
    int          part_count;
    kx_u64       total_size;
    int          active_part;
    pal_file_t  *active_fp;
    kx_u64       cursor;
} split_file_t;

/* Opens a .zim or .zimaa (auto-discovering .zimab, .zimac, ...) */
kx_bool split_file_open(split_file_t *sf, const char *first_path);
void    split_file_close(split_file_t *sf);

/* Random-access read across split part boundaries */
kx_bool split_file_read_at(split_file_t *sf,
                           kx_u64 offset,
                           void *out_buf,
                           size_t len,
                           size_t *out_read);

kx_u64 split_file_total_size(const split_file_t *sf);
int    split_file_part_count(const split_file_t *sf);

#endif /* SPLIT_FILE_H */
