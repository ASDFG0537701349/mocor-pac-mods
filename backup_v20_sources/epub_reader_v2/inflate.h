#ifndef INFLATE_H
#define INFLATE_H

#include <stdint.h>
#include <stddef.h>

/* Returns 0 on success, negative on error. *dst_len holds bytes produced. */
int raw_inflate(const uint8_t *src, uint32_t src_len, uint8_t *dst, uint32_t dst_cap, uint32_t *dst_len);

#endif
