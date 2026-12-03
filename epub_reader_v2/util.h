#ifndef UTIL_H
#define UTIL_H

#include <stdint.h>
#include <stddef.h>

void *k_memcpy(void *dst, const void *src, size_t n);
void *k_memset(void *dst, int c, size_t n);
int   k_memcmp(const void *a, const void *b, size_t n);
size_t k_strlen(const char *s);
int   k_strcmp(const char *a, const char *b);
int   k_stricmp(const char *a, const char *b);
int   k_strncasecmp(const char *a, const char *b, size_t n);
const char *k_stristr(const char *hay, const char *needle);
int   k_ends_with_ci(const char *s, const char *suffix);
void  k_strlcpy(char *dst, const char *src, size_t cap);

size_t k_wstrlen(const uint16_t *w);
void  k_wstrcpy(uint16_t *dst, const uint16_t *src, size_t cap);
void  k_ascii_to_wstr(uint16_t *dst, const char *src, size_t cap);
size_t k_utf8_to_wstr(uint16_t *dst, size_t dst_cap, const char *src, size_t src_len, int strip_nikud);
size_t k_wstr_to_utf8(char *dst, size_t dst_cap, const uint16_t *src);
int   k_wstr_ends_with_ci(const uint16_t *w, const char *suffix);

uint32_t k_fnv1a(const char *s);
void  k_u32_to_str(uint32_t v, char *buf);
void  k_u32_to_wstr(uint32_t v, uint16_t *buf);

#endif
