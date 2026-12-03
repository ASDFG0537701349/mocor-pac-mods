#include "inflate.h"
#include "util.h"
#include "mocor_api.h"

/* Compact, RFC 1951 compliant raw Deflate decompressor (based on tinf design) */
typedef struct {
    uint16_t table[16];
    uint16_t trans[288];
} huff_tree_t;

typedef struct {
    const uint8_t *src;
    uint32_t src_len;
    uint32_t src_pos;
    uint32_t tag;
    uint32_t bitcount;
    uint8_t *dst;
    uint32_t dst_cap;
    uint32_t dst_pos;
    huff_tree_t ltree;
    huff_tree_t dtree;
} inf_state_t;

static int getbit(inf_state_t *d) {
    if (d->bitcount == 0) {
        if (d->src_pos >= d->src_len) return -1;
        d->tag = d->src[d->src_pos++];
        d->bitcount = 8;
    }
    int bit = (int)(d->tag & 1u);
    d->tag >>= 1;
    d->bitcount--;
    return bit;
}

static int read_bits(inf_state_t *d, int num, uint32_t base) {
    uint32_t val = 0;
    for (int i = 0; i < num; i++) {
        int b = getbit(d);
        if (b < 0) return -1;
        val |= (uint32_t)b << i;
    }
    return (int)(val + base);
}

static void build_tree(huff_tree_t *t, const uint8_t *lengths, uint32_t num) {
    uint16_t offs[16];
    for (int i = 0; i < 16; i++) t->table[i] = 0;
    for (uint32_t i = 0; i < num; i++) {
        if (lengths[i] < 16) t->table[lengths[i]]++;
    }
    t->table[0] = 0;
    uint16_t sum = 0;
    for (int i = 0; i < 16; i++) {
        offs[i] = sum;
        sum = (uint16_t)(sum + t->table[i]);
    }
    for (uint32_t i = 0; i < num; i++) {
        uint8_t len = lengths[i];
        if (len != 0 && len < 16) {
            t->trans[offs[len]++] = (uint16_t)i;
        }
    }
}

static int decode_symbol(inf_state_t *d, const huff_tree_t *t) {
    int sum = 0, cur = 0, len = 0;
    do {
        int b = getbit(d);
        if (b < 0) return -1;
        cur = (cur << 1) + b;
        len++;
        if (len >= 16) return -1;
        sum += t->table[len];
        cur -= t->table[len];
    } while (cur >= 0);
    return t->trans[sum + cur];
}

static void build_fixed_trees(huff_tree_t *lt, huff_tree_t *dt) {
    uint8_t lens[288];
    for (int i = 0; i <= 143; i++) lens[i] = 8;
    for (int i = 144; i <= 255; i++) lens[i] = 9;
    for (int i = 256; i <= 279; i++) lens[i] = 7;
    for (int i = 280; i <= 287; i++) lens[i] = 8;
    build_tree(lt, lens, 288);
    for (int i = 0; i < 32; i++) lens[i] = 5;
    build_tree(dt, lens, 32);
}

static int decode_trees(inf_state_t *d, huff_tree_t *lt, huff_tree_t *dt) {
    static const uint8_t clcidx[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    uint8_t lengths[288 + 32];
    int hlit  = read_bits(d, 5, 257);
    int hdist = read_bits(d, 5, 1);
    int hclen = read_bits(d, 4, 4);
    if (hlit < 0 || hdist < 0 || hclen < 0 || hlit > 286 || hdist > 30) return -1;

    for (int i = 0; i < 19; i++) lengths[i] = 0;
    for (int i = 0; i < hclen; i++) {
        int v = read_bits(d, 3, 0);
        if (v < 0) return -1;
        lengths[clcidx[i]] = (uint8_t)v;
    }
    build_tree(lt, lengths, 19);

    int total = hlit + hdist;
    int num = 0;
    while (num < total) {
        int sym = decode_symbol(d, lt);
        if (sym < 0) return -1;
        if (sym < 16) {
            lengths[num++] = (uint8_t)sym;
        } else {
            uint8_t val = 0;
            int rep = 0;
            if (sym == 16) {
                if (num == 0) return -1;
                val = lengths[num - 1];
                rep = read_bits(d, 2, 3);
            } else if (sym == 17) {
                rep = read_bits(d, 3, 3);
            } else {
                rep = read_bits(d, 7, 11);
            }
            if (rep < 0 || num + rep > total) return -1;
            while (rep--) lengths[num++] = val;
        }
    }
    build_tree(lt, lengths, (uint32_t)hlit);
    build_tree(dt, lengths + hlit, (uint32_t)hdist);
    return 0;
}

static int inflate_block_data(inf_state_t *d, const huff_tree_t *lt, const huff_tree_t *dt) {
    static const uint8_t lbits[29] = {
        0,0,0,0,0,0,0,0, 1,1,1,1, 2,2,2,2, 3,3,3,3, 4,4,4,4, 5,5,5,5, 0
    };
    static const uint16_t lbase[29] = {
        3,4,5,6,7,8,9,10, 11,13,15,17, 19,23,27,31, 35,43,51,59,
        67,83,99,115, 131,163,195,227, 258
    };
    static const uint8_t dbits[30] = {
        0,0,0,0, 1,1, 2,2, 3,3, 4,4, 5,5, 6,6, 7,7, 8,8, 9,9, 10,10, 11,11, 12,12, 13,13
    };
    static const uint16_t dbase[30] = {
        1,2,3,4, 5,7, 9,13, 17,25, 33,49, 65,97, 129,193, 257,385,
        513,769, 1025,1537, 2049,3073, 4097,6145, 8193,12289, 16385,24577
    };

    for (;;) {
        int sym = decode_symbol(d, lt);
        if (sym < 0) return -1;
        if (sym == 256) return 0;
        if (sym < 256) {
            if (d->dst_pos >= d->dst_cap) return -2;
            d->dst[d->dst_pos++] = (uint8_t)sym;
        } else {
            sym -= 257;
            if (sym >= 29) return -1;
            int len = read_bits(d, lbits[sym], lbase[sym]);
            int dsym = decode_symbol(d, dt);
            if (len < 0 || dsym < 0 || dsym >= 30) return -1;
            int dist = read_bits(d, dbits[dsym], dbase[dsym]);
            if (dist <= 0 || (uint32_t)dist > d->dst_pos) return -1;
            if (d->dst_pos + (uint32_t)len > d->dst_cap) return -2;
            for (int i = 0; i < len; i++) {
                d->dst[d->dst_pos] = d->dst[d->dst_pos - (uint32_t)dist];
                d->dst_pos++;
            }
        }
    }
}

static int inflate_uncompressed(inf_state_t *d) {
    d->bitcount = 0;
    if (d->src_pos + 4 > d->src_len) return -1;
    uint16_t len = (uint16_t)(d->src[d->src_pos] | (d->src[d->src_pos + 1] << 8));
    uint16_t inv = (uint16_t)(d->src[d->src_pos + 2] | (d->src[d->src_pos + 3] << 8));
    d->src_pos += 4;
    if ((uint16_t)~len != inv) return -1;
    if (d->src_pos + len > d->src_len) return -1;
    if (d->dst_pos + len > d->dst_cap) return -2;
    k_memcpy(d->dst + d->dst_pos, d->src + d->src_pos, len);
    d->src_pos += len;
    d->dst_pos += len;
    return 0;
}

int raw_inflate(const uint8_t *src, uint32_t src_len, uint8_t *dst, uint32_t dst_cap, uint32_t *dst_len) {
    /* state (~1.2 KB of Huffman tables) lives on the heap to keep the MMI task stack small */
    inf_state_t *d = (inf_state_t *)os_alloc(sizeof(inf_state_t));
    if (dst_len) *dst_len = 0;
    if (!d) return -3;
    k_memset(d, 0, sizeof(*d));
    d->src = src;
    d->src_len = src_len;
    d->dst = dst;
    d->dst_cap = dst_cap;

    int res = 0, bfinal = 0;
    do {
        bfinal = getbit(d);
        if (bfinal < 0) { res = -1; break; }
        int btype = read_bits(d, 2, 0);
        if (btype < 0) { res = -1; break; }
        res = -1;
        if (btype == 0) {
            res = inflate_uncompressed(d);
        } else if (btype == 1) {
            build_fixed_trees(&d->ltree, &d->dtree);
            res = inflate_block_data(d, &d->ltree, &d->dtree);
        } else if (btype == 2) {
            res = decode_trees(d, &d->ltree, &d->dtree);
            if (res == 0) res = inflate_block_data(d, &d->ltree, &d->dtree);
        }
        if (res != 0) break;
    } while (!bfinal);

    /* always report what was produced (partial output is kept on truncation, rc -2) */
    if (dst_len) *dst_len = d->dst_pos;
    os_free(d);
    return res;
}
