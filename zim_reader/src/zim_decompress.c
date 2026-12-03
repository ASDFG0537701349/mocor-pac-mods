#include "zim_decompress.h"
#include <string.h>

#ifdef ZIM_ENABLE_ZSTD
#define ZSTD_STATIC_LINKING_ONLY
#include "zstd.h"
#endif

#ifdef ZIM_ENABLE_XZ
#include "xz.h"
#endif

#ifdef ZIM_ENABLE_ZLIB
#include <zlib.h>
#endif

struct zim_decomp_ctx_s {
    kx_u8 in_buf[KIWIX_IO_CHUNK_SIZE];
    kx_u8 out_scratch[KIWIX_IO_CHUNK_SIZE];
#ifdef ZIM_ENABLE_ZSTD
    ZSTD_DCtx *zstd_ctx;
#endif
#ifdef ZIM_ENABLE_XZ
    struct xz_dec *xz_state;
    kx_bool xz_crc_inited;
#endif
    int dummy;
};

/*
 * Streaming sink state machine:
 * Parses blob_offset[target_blob] and blob_offset[target_blob + 1] from the
 * decompressed cluster header table, skips until blob_start, then copies up
 * to max_out - 1 bytes into out_buf and terminates decompression immediately.
 */
typedef struct {
    kx_u32  target_blob;
    size_t  off_sz;       /* 4 or 8 */
    kx_u64  stream_pos;
    kx_u64  tbl_start;
    kx_u64  tbl_end;
    kx_u8   tbl_buf[16];
    kx_bool have_bounds;
    kx_u64  blob_start;
    kx_u64  blob_end;

    char   *out_buf;
    size_t  max_copy;     /* max_out - 1 */
    size_t  copied;
    kx_bool truncated;
    kx_bool done;
    kx_bool corrupt;
} blob_sink_t;

static void sink_init(blob_sink_t *s,
                      kx_u32 target_blob,
                      kx_bool is_extended,
                      char *out_buf,
                      size_t max_out)
{
    memset(s, 0, sizeof(*s));
    s->target_blob = target_blob;
    s->off_sz = is_extended ? 8 : 4;
    s->tbl_start = (kx_u64)target_blob * (kx_u64)s->off_sz;
    s->tbl_end = s->tbl_start + (kx_u64)(2 * s->off_sz);
    s->out_buf = out_buf;
    s->max_copy = (max_out > 0) ? (max_out - 1) : 0;
}

static void sink_feed(blob_sink_t *s, const kx_u8 *data, size_t len)
{
    size_t pos = 0;

    while (pos < len && !s->done && !s->corrupt) {
        if (!s->have_bounds) {
            if (s->stream_pos < s->tbl_end) {
                size_t avail = len - pos;
                kx_u64 need_end = s->tbl_end - s->stream_pos;
                size_t step = ((kx_u64)avail < need_end) ? avail : (size_t)need_end;

                if (s->stream_pos + (kx_u64)step > s->tbl_start) {
                    kx_u64 copy_from_stream = (s->stream_pos > s->tbl_start) ? s->stream_pos : s->tbl_start;
                    size_t skip = (size_t)(copy_from_stream - s->stream_pos);
                    size_t tbl_off = (size_t)(copy_from_stream - s->tbl_start);
                    size_t tbl_copy = step - skip;
                    memcpy(s->tbl_buf + tbl_off, data + pos + skip, tbl_copy);
                }

                pos += step;
                s->stream_pos += (kx_u64)step;

                if (s->stream_pos == s->tbl_end) {
                    if (s->off_sz == 8) {
                        s->blob_start = kx_read_le64(s->tbl_buf);
                        s->blob_end   = kx_read_le64(s->tbl_buf + 8);
                    } else {
                        s->blob_start = (kx_u64)kx_read_le32(s->tbl_buf);
                        s->blob_end   = (kx_u64)kx_read_le32(s->tbl_buf + 4);
                    }
                    if (s->blob_end < s->blob_start || s->blob_start < s->tbl_end) {
                        s->corrupt = KX_TRUE;
                        return;
                    }
                    s->have_bounds = KX_TRUE;
                    if (s->blob_start == s->blob_end) {
                        s->done = KX_TRUE;
                        return;
                    }
                }
                continue;
            }
        }

        /* Skip bytes before blob_start */
        if (s->stream_pos < s->blob_start) {
            kx_u64 gap = s->blob_start - s->stream_pos;
            size_t avail = len - pos;
            size_t step = ((kx_u64)avail < gap) ? avail : (size_t)gap;
            pos += step;
            s->stream_pos += (kx_u64)step;
            continue;
        }

        /* Copy payload inside [blob_start, blob_end) */
        if (s->stream_pos < s->blob_end) {
            kx_u64 rem_blob = s->blob_end - s->stream_pos;
            size_t avail = len - pos;
            size_t step = ((kx_u64)avail < rem_blob) ? avail : (size_t)rem_blob;
            size_t cap_left = s->max_copy - s->copied;

            if (step > cap_left) {
                if (cap_left > 0) {
                    memcpy(s->out_buf + s->copied, data + pos, cap_left);
                    s->copied += cap_left;
                }
                s->truncated = KX_TRUE;
                s->done = KX_TRUE;
                return;
            }

            if (step > 0) {
                memcpy(s->out_buf + s->copied, data + pos, step);
                s->copied += step;
            }
            pos += step;
            s->stream_pos += (kx_u64)step;
            if (s->stream_pos >= s->blob_end) {
                s->done = KX_TRUE;
                return;
            }
        } else {
            s->done = KX_TRUE;
            return;
        }
    }
}

zim_decomp_ctx_t *zim_decomp_create(void)
{
    zim_decomp_ctx_t *ctx = (zim_decomp_ctx_t *)pal_calloc(1, sizeof(zim_decomp_ctx_t));
    if (!ctx) {
        return NULL;
    }
#ifdef ZIM_ENABLE_ZSTD
    ctx->zstd_ctx = ZSTD_createDCtx();
#endif
#ifdef ZIM_ENABLE_XZ
    if (!ctx->xz_crc_inited) {
        xz_crc32_init();
        ctx->xz_crc_inited = KX_TRUE;
    }
    /* Allocate up to KIWIX_MAX_DECOMP_WINDOW dictionary dynamically */
    ctx->xz_state = xz_dec_init(XZ_DYNALLOC, KIWIX_MAX_DECOMP_WINDOW);
#endif
    return ctx;
}

void zim_decomp_destroy(zim_decomp_ctx_t *ctx)
{
    if (!ctx) {
        return;
    }
#ifdef ZIM_ENABLE_ZSTD
    if (ctx->zstd_ctx) {
        ZSTD_freeDCtx(ctx->zstd_ctx);
        ctx->zstd_ctx = NULL;
    }
#endif
#ifdef ZIM_ENABLE_XZ
    if (ctx->xz_state) {
        xz_dec_end(ctx->xz_state);
        ctx->xz_state = NULL;
    }
#endif
    pal_free(ctx);
}

zim_decomp_err_t zim_cluster_inspect(split_file_t *sf,
                                     kx_u64 cluster_offset,
                                     kx_u8 *out_comp_type,
                                     kx_bool *out_extended)
{
    kx_u8 info = 0;
    size_t got = 0;

    if (!sf || !out_comp_type || !out_extended) {
        return ZIM_DECOMP_ERR_IO;
    }
    if (!split_file_read_at(sf, cluster_offset, &info, 1, &got) || got != 1) {
        return ZIM_DECOMP_ERR_IO;
    }
    *out_comp_type = (kx_u8)(info & 0x0F);
    *out_extended = ((info & 0x10) != 0) ? KX_TRUE : KX_FALSE;
    return ZIM_DECOMP_OK;
}

zim_decomp_err_t zim_cluster_uncompressed_blob_range(split_file_t *sf,
                                                     kx_u64 cluster_offset,
                                                     kx_bool is_extended,
                                                     kx_u32 blob_idx,
                                                     kx_u64 *out_start,
                                                     kx_u64 *out_end)
{
    size_t off_sz = is_extended ? 8 : 4;
    kx_u8 buf[16];
    size_t got = 0;
    kx_u64 table_off = cluster_offset + 1 + (kx_u64)blob_idx * (kx_u64)off_sz;

    if (!split_file_read_at(sf, table_off, buf, off_sz * 2, &got) || got != off_sz * 2) {
        return ZIM_DECOMP_ERR_IO;
    }
    if (is_extended) {
        *out_start = kx_read_le64(buf);
        *out_end   = kx_read_le64(buf + 8);
    } else {
        *out_start = (kx_u64)kx_read_le32(buf);
        *out_end   = (kx_u64)kx_read_le32(buf + 4);
    }
    if (*out_end < *out_start) {
        return ZIM_DECOMP_ERR_BAD_BLOB;
    }
    return ZIM_DECOMP_OK;
}

static zim_decomp_err_t read_uncompressed_blob(split_file_t *sf,
                                               kx_u64 cluster_offset,
                                               kx_bool is_extended,
                                               kx_u32 blob_idx,
                                               char *out_buf,
                                               size_t max_out,
                                               size_t *out_len,
                                               kx_bool *out_truncated)
{
    kx_u64 bstart = 0;
    kx_u64 bend = 0;
    kx_u64 blen;
    size_t to_copy;
    size_t got = 0;
    zim_decomp_err_t err;

    err = zim_cluster_uncompressed_blob_range(sf, cluster_offset, is_extended,
                                              blob_idx, &bstart, &bend);
    if (err != ZIM_DECOMP_OK) {
        return err;
    }

    blen = bend - bstart;
    if (max_out == 0) {
        return ZIM_DECOMP_ERR_OOM;
    }
    to_copy = (blen > (kx_u64)(max_out - 1)) ? (max_out - 1) : (size_t)blen;
    if (blen > (kx_u64)(max_out - 1) && out_truncated) {
        *out_truncated = KX_TRUE;
    }
    if (to_copy > 0) {
        if (!split_file_read_at(sf, cluster_offset + 1 + bstart, out_buf, to_copy, &got)) {
            return ZIM_DECOMP_ERR_IO;
        }
    }
    out_buf[got] = '\0';
    if (out_len) {
        *out_len = got;
    }
    return ZIM_DECOMP_OK;
}

#ifdef ZIM_ENABLE_ZSTD
static zim_decomp_err_t stream_zstd_blob(zim_decomp_ctx_t *ctx,
                                         split_file_t *sf,
                                         kx_u64 payload_off,
                                         kx_u64 payload_max,
                                         kx_bool is_extended,
                                         kx_u32 blob_idx,
                                         char *out_buf,
                                         size_t max_out,
                                         size_t *out_len,
                                         kx_bool *out_truncated)
{
    blob_sink_t sink;
    kx_u64 read_off = payload_off;
    kx_u64 rem = payload_max;
    kx_bool header_checked = KX_FALSE;

    if (!ctx->zstd_ctx) {
        ctx->zstd_ctx = ZSTD_createDCtx();
        if (!ctx->zstd_ctx) {
            return ZIM_DECOMP_ERR_OOM;
        }
    }
    /* A contiguous output buffer also serves as the Zstd history. This avoids
       allocating the full advertised window for a much smaller cluster. */
    size_t capacity = 2u * 1024u * 1024u;
    void *history = pal_malloc(capacity);
    if (!history) return ZIM_DECOMP_ERR_OOM;
    ZSTD_outBuffer out = { history, capacity, 0 };
    ZSTD_DCtx_reset(ctx->zstd_ctx, ZSTD_reset_session_only);
    ZSTD_DCtx_setParameter(ctx->zstd_ctx, ZSTD_d_stableOutBuffer, 1);
    sink_init(&sink, blob_idx, is_extended, out_buf, max_out);
    while (!sink.done && !sink.corrupt && rem) {
        size_t chunk = rem > KIWIX_IO_CHUNK_SIZE ? KIWIX_IO_CHUNK_SIZE : (size_t)rem;
        size_t got = 0;
        if (!split_file_read_at(sf, read_off, ctx->in_buf, chunk, &got) || !got) break;
        if (!header_checked) {
            ZSTD_frameHeader fh;
            if (ZSTD_getFrameHeader(&fh, ctx->in_buf, got) != 0 ||
                fh.windowSize > KIWIX_MAX_DECOMP_WINDOW) break;
            header_checked = KX_TRUE;
        }
        read_off += got;
        rem -= got;
        ZSTD_inBuffer in = { ctx->in_buf, got, 0 };
        while (in.pos < got && !sink.done && !sink.corrupt) {
            size_t before = out.pos;
            size_t ret = ZSTD_decompressStream(ctx->zstd_ctx, &out, &in);
            if (ZSTD_isError(ret) || (out.pos == capacity && ret)) {
                pal_free(history);
                return ZIM_DECOMP_ERR_CORRUPT;
            }
            sink_feed(&sink, (const kx_u8 *)history + before, out.pos - before);
        }
    }
    pal_free(history);
    if (sink.corrupt || !sink.done) return ZIM_DECOMP_ERR_BAD_BLOB;
    out_buf[sink.copied] = '\0';
    if (out_len) {
        *out_len = sink.copied;
    }
    if (out_truncated) {
        *out_truncated = sink.truncated;
    }
    return ZIM_DECOMP_OK;
}
#endif /* ZIM_ENABLE_ZSTD */

#ifdef ZIM_ENABLE_XZ
static zim_decomp_err_t stream_xz_blob(zim_decomp_ctx_t *ctx,
                                       split_file_t *sf,
                                       kx_u64 payload_off,
                                       kx_u64 payload_max,
                                       kx_bool is_extended,
                                       kx_u32 blob_idx,
                                       char *out_buf,
                                       size_t max_out,
                                       size_t *out_len,
                                       kx_bool *out_truncated)
{
    blob_sink_t sink;
    kx_u64 read_off = payload_off;
    kx_u64 rem = payload_max;
    struct xz_buf b;

    if (!ctx->xz_state) {
        if (!ctx->xz_crc_inited) {
            xz_crc32_init();
            ctx->xz_crc_inited = KX_TRUE;
        }
        ctx->xz_state = xz_dec_init(XZ_DYNALLOC, KIWIX_MAX_DECOMP_WINDOW);
        if (!ctx->xz_state) {
            return ZIM_DECOMP_ERR_OOM;
        }
    } else {
        xz_dec_reset(ctx->xz_state);
    }

    sink_init(&sink, blob_idx, is_extended, out_buf, max_out);
    memset(&b, 0, sizeof(b));

    while (!sink.done && !sink.corrupt && rem > 0) {
        size_t chunk = (rem > KIWIX_IO_CHUNK_SIZE) ? KIWIX_IO_CHUNK_SIZE : (size_t)rem;
        size_t got = 0;

        if (!split_file_read_at(sf, read_off, ctx->in_buf, chunk, &got) || got == 0) {
            break;
        }
        read_off += (kx_u64)got;
        rem -= (kx_u64)got;

        b.in = ctx->in_buf;
        b.in_pos = 0;
        b.in_size = got;

        while (b.in_pos < b.in_size && !sink.done && !sink.corrupt) {
            enum xz_ret ret;
            b.out = ctx->out_scratch;
            b.out_pos = 0;
            b.out_size = sizeof(ctx->out_scratch);

            ret = xz_dec_run(ctx->xz_state, &b);
            if (b.out_pos > 0) {
                sink_feed(&sink, ctx->out_scratch, b.out_pos);
            }
            if (ret == XZ_STREAM_END) {
                break;
            }
            if (ret == XZ_MEM_ERROR || ret == XZ_MEMLIMIT_ERROR) {
                return ZIM_DECOMP_ERR_OOM;
            }
            if (ret != XZ_OK && ret != XZ_UNSUPPORTED_CHECK) {
                return ZIM_DECOMP_ERR_CORRUPT;
            }
        }
    }

    if (sink.corrupt) {
        return ZIM_DECOMP_ERR_BAD_BLOB;
    }
    if (!sink.have_bounds) {
        return ZIM_DECOMP_ERR_CORRUPT;
    }
    out_buf[sink.copied] = '\0';
    if (out_len) {
        *out_len = sink.copied;
    }
    if (out_truncated) {
        *out_truncated = sink.truncated;
    }
    return ZIM_DECOMP_OK;
}
#endif /* ZIM_ENABLE_XZ */

#ifdef ZIM_ENABLE_ZLIB
static zim_decomp_err_t stream_zlib_blob(zim_decomp_ctx_t *ctx,
                                         split_file_t *sf,
                                         kx_u64 payload_off,
                                         kx_u64 payload_max,
                                         kx_bool is_extended,
                                         kx_u32 blob_idx,
                                         char *out_buf,
                                         size_t max_out,
                                         size_t *out_len,
                                         kx_bool *out_truncated)
{
    blob_sink_t sink;
    kx_u64 read_off = payload_off;
    kx_u64 rem = payload_max;
    z_stream zs;
    int zret;

    memset(&zs, 0, sizeof(zs));
    if (inflateInit(&zs) != Z_OK) {
        return ZIM_DECOMP_ERR_OOM;
    }
    sink_init(&sink, blob_idx, is_extended, out_buf, max_out);

    while (!sink.done && !sink.corrupt && rem > 0) {
        size_t chunk = (rem > KIWIX_IO_CHUNK_SIZE) ? KIWIX_IO_CHUNK_SIZE : (size_t)rem;
        size_t got = 0;

        if (!split_file_read_at(sf, read_off, ctx->in_buf, chunk, &got) || got == 0) {
            break;
        }
        read_off += (kx_u64)got;
        rem -= (kx_u64)got;

        zs.next_in = ctx->in_buf;
        zs.avail_in = (uInt)got;

        while (zs.avail_in > 0 && !sink.done && !sink.corrupt) {
            size_t produced;
            zs.next_out = ctx->out_scratch;
            zs.avail_out = (uInt)sizeof(ctx->out_scratch);
            zret = inflate(&zs, Z_NO_FLUSH);
            produced = sizeof(ctx->out_scratch) - zs.avail_out;
            if (produced > 0) {
                sink_feed(&sink, ctx->out_scratch, produced);
            }
            if (zret == Z_STREAM_END) {
                break;
            }
            if (zret != Z_OK && zret != Z_BUF_ERROR) {
                inflateEnd(&zs);
                return ZIM_DECOMP_ERR_CORRUPT;
            }
        }
    }

    inflateEnd(&zs);
    if (sink.corrupt) {
        return ZIM_DECOMP_ERR_BAD_BLOB;
    }
    if (!sink.have_bounds) {
        return ZIM_DECOMP_ERR_CORRUPT;
    }
    out_buf[sink.copied] = '\0';
    if (out_len) {
        *out_len = sink.copied;
    }
    if (out_truncated) {
        *out_truncated = sink.truncated;
    }
    return ZIM_DECOMP_OK;
}
#endif /* ZIM_ENABLE_ZLIB */

zim_decomp_err_t zim_cluster_read_blob(zim_decomp_ctx_t *ctx,
                                       split_file_t *sf,
                                       kx_u64 cluster_offset,
                                       kx_u64 cluster_max_bytes,
                                       kx_u32 blob_idx,
                                       char *out_buf,
                                       size_t max_out,
                                       size_t *out_len,
                                       kx_bool *out_truncated)
{
    kx_u8 comp_type = 0;
    kx_bool is_extended = KX_FALSE;
    zim_decomp_err_t err;
    kx_u64 payload_off;
    kx_u64 payload_max;

    if (out_len) {
        *out_len = 0;
    }
    if (out_truncated) {
        *out_truncated = KX_FALSE;
    }
    if (!ctx || !sf || !out_buf || max_out == 0) {
        return ZIM_DECOMP_ERR_IO;
    }

    err = zim_cluster_inspect(sf, cluster_offset, &comp_type, &is_extended);
    if (err != ZIM_DECOMP_OK) {
        return err;
    }

    if (comp_type == ZIM_COMP_DEFAULT || comp_type == ZIM_COMP_NONE) {
        return read_uncompressed_blob(sf, cluster_offset, is_extended, blob_idx,
                                      out_buf, max_out, out_len, out_truncated);
    }

    payload_off = cluster_offset + 1;
    payload_max = (cluster_max_bytes > 1) ? (cluster_max_bytes - 1) : 0;

    if (comp_type == ZIM_COMP_ZSTD) {
#ifdef ZIM_ENABLE_ZSTD
        return stream_zstd_blob(ctx, sf, payload_off, payload_max, is_extended,
                                blob_idx, out_buf, max_out, out_len, out_truncated);
#else
        return ZIM_DECOMP_ERR_UNSUPPORTED;
#endif
    }

    if (comp_type == ZIM_COMP_LZMA2) {
#ifdef ZIM_ENABLE_XZ
        return stream_xz_blob(ctx, sf, payload_off, payload_max, is_extended,
                              blob_idx, out_buf, max_out, out_len, out_truncated);
#else
        return ZIM_DECOMP_ERR_UNSUPPORTED;
#endif
    }

    if (comp_type == ZIM_COMP_ZLIB) {
#ifdef ZIM_ENABLE_ZLIB
        return stream_zlib_blob(ctx, sf, payload_off, payload_max, is_extended,
                                blob_idx, out_buf, max_out, out_len, out_truncated);
#else
        return ZIM_DECOMP_ERR_UNSUPPORTED;
#endif
    }

    return ZIM_DECOMP_ERR_UNSUPPORTED;
}

const char *zim_decomp_err_str(zim_decomp_err_t err)
{
    switch (err) {
    case ZIM_DECOMP_OK: return "OK";
    case ZIM_DECOMP_ERR_IO: return "SD I/O read error";
    case ZIM_DECOMP_ERR_CORRUPT: return "Corrupt compressed cluster";
    case ZIM_DECOMP_ERR_UNSUPPORTED: return "Compression not enabled in build";
    case ZIM_DECOMP_ERR_OOM: return "Cluster window exceeds RAM limit";
    case ZIM_DECOMP_ERR_BAD_BLOB: return "Invalid blob offset";
    default: return "Unknown error";
    }
}
