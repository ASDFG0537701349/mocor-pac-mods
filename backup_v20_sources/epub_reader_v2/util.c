#include "util.h"

void *memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    while (n--) *d++ = *s++;
    return dst;
}

void *memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d < s) {
        while (n--) *d++ = *s++;
    } else if (d > s) {
        d += n;
        s += n;
        while (n--) *--d = *--s;
    }
    return dst;
}

void *memset(void *dst, int c, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    while (n--) *d++ = (uint8_t)c;
    return dst;
}

int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    while (n--) {
        if (*pa != *pb) return (int)*pa - (int)*pb;
        pa++;
        pb++;
    }
    return 0;
}

void *k_memcpy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
void *k_memset(void *dst, int c, size_t n) { return memset(dst, c, n); }
int   k_memcmp(const void *a, const void *b, size_t n) { return memcmp(a, b, n); }

static char to_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

size_t k_strlen(const char *s) {
    size_t n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

int k_strcmp(const char *a, const char *b) {
    while (*a && (*a == *b)) { a++; b++; }
    return (uint8_t)*a - (uint8_t)*b;
}

int k_stricmp(const char *a, const char *b) {
    while (*a && to_lower(*a) == to_lower(*b)) { a++; b++; }
    return (uint8_t)to_lower(*a) - (uint8_t)to_lower(*b);
}

int k_strncasecmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char ca = to_lower(a[i]);
        char cb = to_lower(b[i]);
        if (ca != cb || !ca) return (uint8_t)ca - (uint8_t)cb;
    }
    return 0;
}

const char *k_stristr(const char *hay, const char *needle) {
    size_t nl = k_strlen(needle);
    if (nl == 0) return hay;
    for (; *hay; hay++) {
        if (to_lower(*hay) == to_lower(*needle)) {
            if (k_strncasecmp(hay, needle, nl) == 0) return hay;
        }
    }
    return NULL;
}

int k_ends_with_ci(const char *s, const char *suffix) {
    size_t sl = k_strlen(s), xl = k_strlen(suffix);
    if (sl < xl) return 0;
    return k_stricmp(s + sl - xl, suffix) == 0;
}

void k_strlcpy(char *dst, const char *src, size_t cap) {
    if (!cap) return;
    size_t i = 0;
    if (src) {
        while (i + 1 < cap && src[i]) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}

size_t k_wstrlen(const uint16_t *w) {
    size_t n = 0;
    if (!w) return 0;
    while (w[n]) n++;
    return n;
}

void k_wstrcpy(uint16_t *dst, const uint16_t *src, size_t cap) {
    if (!cap) return;
    size_t i = 0;
    if (src) {
        while (i + 1 < cap && src[i]) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}

void k_ascii_to_wstr(uint16_t *dst, const char *src, size_t cap) {
    if (!cap) return;
    size_t i = 0;
    while (i + 1 < cap && src[i]) {
        dst[i] = (uint8_t)src[i];
        i++;
    }
    dst[i] = 0;
}

static int is_nikud_or_cantillation(uint32_t cp) {
    /* Hebrew cantillation + points U+0591..U+05C7, excluding maqaf 05BE, paseq 05C0, sof pasuq 05C3 */
    if (cp >= 0x0591 && cp <= 0x05C7) {
        if (cp == 0x05BE || cp == 0x05C0 || cp == 0x05C3 || cp == 0x05C6) return 0;
        return 1;
    }
    return 0;
}

size_t k_utf8_to_wstr(uint16_t *dst, size_t dst_cap, const char *src, size_t src_len, int strip_nikud) {
    if (!dst || dst_cap == 0) return 0;
    size_t out = 0;
    size_t i = 0;
    while (i < src_len && out + 1 < dst_cap) {
        uint8_t c = (uint8_t)src[i];
        if (c == 0) break;
        uint32_t cp = 0;
        if (c < 0x80) {
            cp = c;
            i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < src_len) {
            cp = ((uint32_t)(c & 0x1F) << 6) | ((uint8_t)src[i + 1] & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < src_len) {
            cp = ((uint32_t)(c & 0x0F) << 12) | (((uint8_t)src[i + 1] & 0x3F) << 6) | ((uint8_t)src[i + 2] & 0x3F);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < src_len) {
            cp = 0x20; /* BMP fallback */
            i += 4;
        } else {
            cp = '?';
            i += 1;
        }
        if (strip_nikud && is_nikud_or_cantillation(cp)) continue;
        if (cp <= 0xFFFF) {
            dst[out++] = (uint16_t)cp;
        }
    }
    dst[out] = 0;
    return out;
}

size_t k_wstr_to_utf8(char *dst, size_t dst_cap, const uint16_t *src) {
    if (!dst || dst_cap == 0) return 0;
    size_t out = 0;
    for (size_t i = 0; src[i]; i++) {
        uint16_t ch = src[i];
        if (ch < 0x80) {
            if (out + 1 >= dst_cap) break;
            dst[out++] = (char)ch;
        } else if (ch < 0x800) {
            if (out + 2 >= dst_cap) break;
            dst[out++] = (char)(0xC0 | (ch >> 6));
            dst[out++] = (char)(0x80 | (ch & 0x3F));
        } else {
            if (out + 3 >= dst_cap) break;
            dst[out++] = (char)(0xE0 | (ch >> 12));
            dst[out++] = (char)(0x80 | ((ch >> 6) & 0x3F));
            dst[out++] = (char)(0x80 | (ch & 0x3F));
        }
    }
    dst[out] = 0;
    return out;
}

int k_wstr_ends_with_ci(const uint16_t *w, const char *suffix) {
    size_t wl = k_wstrlen(w), xl = k_strlen(suffix);
    if (wl < xl) return 0;
    for (size_t i = 0; i < xl; i++) {
        uint16_t ch = w[wl - xl + i];
        if (ch > 0x7F) return 0;
        if (to_lower((char)ch) != to_lower(suffix[i])) return 0;
    }
    return 1;
}

uint32_t k_fnv1a(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) {
        h ^= (uint8_t)*s++;
        h *= 16777619u;
    }
    return h;
}

void k_u32_to_str(uint32_t v, char *buf) {
    char tmp[12];
    int n = 0;
    if (v == 0) {
        buf[0] = '0'; buf[1] = 0; return;
    }
    while (v) {
        tmp[n++] = (char)('0' + (v % 10));
        v /= 10;
    }
    for (int i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
    buf[n] = 0;
}

void k_u32_to_wstr(uint32_t v, uint16_t *buf) {
    char tmp[12];
    k_u32_to_str(v, tmp);
    for (int i = 0; tmp[i]; i++) buf[i] = (uint16_t)tmp[i];
    buf[k_strlen(tmp)] = 0;
}

/* Fix MMISMS_SetAutoSignature (0x885EE83E): zero-pad 44-byte NV buffer and clamp to 20 chars */
uint32_t SmsSetAutoSignatureHook(const uint16_t *wstr, uint32_t len) {
    uint16_t buf[22];
    k_memset(buf, 0, sizeof(buf));
    if (wstr && len > 0) {
        uint32_t n = (len > 20u) ? 20u : len;
        for (uint32_t i = 0; i < n; i++) buf[i] = wstr[i];
    }
    return ((uint32_t (*)(uint32_t, const void *))(0x88B50E7Du))(0x00070016u, buf);
}

/* Fix MMISMS_GetAutoSignatureStatus (0x885EE7F6): return 0 if signature text is empty */
uint32_t SmsAutoSigStatusHook(void) {
    if (!((uint32_t (*)(void))(0x885EE7D5u))()) return 0;
    uint32_t op = *(volatile uint32_t *)(0x81ACCD44u + 0xBC8u);
    if (op == 2u || op == 3u) return 0;
    uint16_t buf[22];
    k_memset(buf, 0, sizeof(buf));
    uint16_t slen = ((uint16_t (*)(uint16_t *))(0x885EE815u))(buf);
    return (slen > 0u) ? 1u : 0u;
}
