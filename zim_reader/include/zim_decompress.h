#ifndef ZIM_DECOMPRESS_H
#define ZIM_DECOMPRESS_H

#include "kiwix_types.h"
#include "kiwix_config.h"
#include "split_file.h"

/* ZIM cluster compression types (lower nibble of cluster header byte) */
typedef enum {
    ZIM_COMP_DEFAULT = 0, /* Obsolete uncompressed */
    ZIM_COMP_NONE    = 1, /* Uncompressed */
    ZIM_COMP_ZLIB    = 2, /* Deprecated */
    ZIM_COMP_BZIP2   = 3, /* Deprecated */
    ZIM_COMP_LZMA2   = 4, /* XZ stream */
    ZIM_COMP_ZSTD    = 5  /* Zstandard */
} zim_comp_type_t;

typedef enum {
    ZIM_DECOMP_OK = 0,
    ZIM_DECOMP_ERR_IO = -1,
    ZIM_DECOMP_ERR_CORRUPT = -2,
    ZIM_DECOMP_ERR_UNSUPPORTED = -3,
    ZIM_DECOMP_ERR_OOM = -4,
    ZIM_DECOMP_ERR_BAD_BLOB = -5
} zim_decomp_err_t;

/* Reusable decompression context to avoid heap fragmentation on ThreadX/Mocor */
typedef struct zim_decomp_ctx_s zim_decomp_ctx_t;

zim_decomp_ctx_t *zim_decomp_create(void);
void              zim_decomp_destroy(zim_decomp_ctx_t *ctx);

/*
 * Reads uncompressed cluster header info (compression type, extended flag,
 * and if uncompressed, optional direct blob byte range).
 */
zim_decomp_err_t zim_cluster_inspect(split_file_t *sf,
                                     kx_u64 cluster_offset,
                                     kx_u8 *out_comp_type,
                                     kx_bool *out_extended);

/*
 * Reads exact byte range [out_start, out_end) for an UNCOMPRESSED cluster's blob.
 * Offsets returned are relative to cluster_offset + 1.
 */
zim_decomp_err_t zim_cluster_uncompressed_blob_range(split_file_t *sf,
                                                     kx_u64 cluster_offset,
                                                     kx_bool is_extended,
                                                     kx_u32 blob_idx,
                                                     kx_u64 *out_start,
                                                     kx_u64 *out_end);

/*
 * Streaming extraction of a single blob from a compressed or uncompressed cluster.
 * Allocates NO full-cluster buffer; streams in small 8 KB chunks and stops as soon
 * as blob_end (or max_out - 1) is reached.
 */
zim_decomp_err_t zim_cluster_read_blob(zim_decomp_ctx_t *ctx,
                                       split_file_t *sf,
                                       kx_u64 cluster_offset,
                                       kx_u64 cluster_max_bytes,
                                       kx_u32 blob_idx,
                                       char *out_buf,
                                       size_t max_out,
                                       size_t *out_len,
                                       kx_bool *out_truncated);

const char *zim_decomp_err_str(zim_decomp_err_t err);

#endif /* ZIM_DECOMPRESS_H */
