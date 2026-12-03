/* Small C runtime subset for the freestanding ZIM app and Zstandard decoder. */
#include "pal.h"
#include <stdarg.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>

void *memcpy(void *dst, const void *src, size_t n) {
    unsigned char *d = dst; const unsigned char *s = src;
    while (n--) *d++ = *s++;
    return dst;
}
void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = dst; const unsigned char *s = src;
    if (d < s) { while (n--) *d++ = *s++; }
    else if (d > s) { d += n; s += n; while (n--) *--d = *--s; }
    return dst;
}
void *memset(void *dst, int ch, size_t n) {
    unsigned char *d = dst;
    while (n--) *d++ = (unsigned char)ch;
    return dst;
}
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    while (n--) { if (*x != *y) return (int)*x - (int)*y; ++x; ++y; }
    return 0;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) ++n; return n; }
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
char *strncpy(char *d, const char *s, size_t n) {
    char *r = d;
    while (n && *s) { *d++ = *s++; --n; }
    while (n--) *d++ = 0;
    return r;
}
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { ++a; ++b; --n; }
    return n ? (unsigned char)*a - (unsigned char)*b : 0;
}
char *strchr(const char *s, int ch) {
    for (;;) { if (*s == ch) return (char *)s; if (!*s) return NULL; ++s; }
}
char *strrchr(const char *s, int ch) {
    const char *last = NULL;
    for (;;) { if (*s == ch) last = s; if (!*s) return (char *)last; ++s; }
}
int tolower(int c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }
int isspace(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v'; }

void *malloc(size_t n) { return pal_malloc(n); }
void *calloc(size_t n, size_t s) { return pal_calloc(n, s); }
void *realloc(void *p, size_t n) { return pal_realloc(p, n); }
void free(void *p) { pal_free(p); }

unsigned long strtoul(const char *s, char **end, int base) {
    unsigned long v = 0;
    if (base != 10 && base != 0) { if (end) *end = (char *)s; return 0; }
    while (isspace(*s)) ++s;
    while (*s >= '0' && *s <= '9') { v = v * 10 + (unsigned)(*s++ - '0'); }
    if (end) *end = (char *)s;
    return v;
}
int sscanf(const char *s, const char *fmt, ...) {
    va_list ap; int count = 0;
    va_start(ap, fmt);
    while (*fmt) {
        if (isspace(*fmt)) { while (isspace(*fmt)) ++fmt; while (isspace(*s)) ++s; continue; }
        if (*fmt == '%' && fmt[1] == 'd') {
            int sign = 1, value = 0, any = 0;
            int *out = va_arg(ap, int *);
            fmt += 2; while (isspace(*s)) ++s;
            if (*s == '-') { sign = -1; ++s; }
            while (*s >= '0' && *s <= '9') { value = value * 10 + (*s++ - '0'); any = 1; }
            if (!any) break;
            *out = value * sign; ++count;
        } else if (*fmt == *s && *s) { ++fmt; ++s; }
        else break;
    }
    va_end(ap);
    return count;
}
static void append(char *dst, size_t cap, size_t *len, char ch) {
    if (cap && *len < cap - 1) dst[*len] = ch;
    ++*len;
}
static void append_uint(char *dst, size_t cap, size_t *len, unsigned value) {
    char tmp[12]; unsigned n = 0;
    do { tmp[n++] = '0' + value % 10; value /= 10; } while (value);
    while (n) append(dst, cap, len, tmp[--n]);
}
int snprintf(char *dst, size_t cap, const char *fmt, ...) {
    va_list ap; size_t len = 0;
    va_start(ap, fmt);
    while (*fmt) {
        if (*fmt != '%') { append(dst, cap, &len, *fmt++); continue; }
        ++fmt;
        if (*fmt == '%') { append(dst, cap, &len, '%'); ++fmt; }
        else if (*fmt == 's') {
            const char *s = va_arg(ap, const char *); ++fmt;
            if (!s) s = "";
            while (*s) append(dst, cap, &len, *s++);
        } else if (*fmt == 'd') {
            int v = va_arg(ap, int); ++fmt;
            if (v < 0) { append(dst, cap, &len, '-'); append_uint(dst, cap, &len, 0u - (unsigned)v); }
            else append_uint(dst, cap, &len, (unsigned)v);
        } else if (*fmt == 'u') { append_uint(dst, cap, &len, va_arg(ap, unsigned)); ++fmt; }
        else if (*fmt) { append(dst, cap, &len, '%'); append(dst, cap, &len, *fmt++); }
    }
    va_end(ap);
    if (cap) dst[len < cap ? len : cap - 1] = 0;
    return (int)len;
}
