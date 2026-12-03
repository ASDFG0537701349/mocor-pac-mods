#include "utf8_hebrew.h"
#include <string.h>

const char *kx_utf8_next(const char *p, const char *end, kx_u32 *out_cp)
{
    kx_u8 b0;

    if (!p || p >= end) {
        if (out_cp) *out_cp = 0;
        return p;
    }
    b0 = (kx_u8)p[0];
    if (b0 < 0x80) {
        if (out_cp) *out_cp = b0;
        return p + 1;
    }
    if ((b0 & 0xE0) == 0xC0 && (p + 1 < end)) {
        kx_u8 b1 = (kx_u8)p[1];
        if ((b1 & 0xC0) == 0x80) {
            if (out_cp) *out_cp = ((kx_u32)(b0 & 0x1F) << 6) | (b1 & 0x3F);
            return p + 2;
        }
    }
    if ((b0 & 0xF0) == 0xE0 && (p + 2 < end)) {
        kx_u8 b1 = (kx_u8)p[1];
        kx_u8 b2 = (kx_u8)p[2];
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80) {
            if (out_cp) {
                *out_cp = ((kx_u32)(b0 & 0x0F) << 12) |
                          ((kx_u32)(b1 & 0x3F) << 6) |
                          (b2 & 0x3F);
            }
            return p + 3;
        }
    }
    if ((b0 & 0xF8) == 0xF0 && (p + 3 < end)) {
        kx_u8 b1 = (kx_u8)p[1];
        kx_u8 b2 = (kx_u8)p[2];
        kx_u8 b3 = (kx_u8)p[3];
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80) {
            if (out_cp) {
                *out_cp = ((kx_u32)(b0 & 0x07) << 18) |
                          ((kx_u32)(b1 & 0x3F) << 12) |
                          ((kx_u32)(b2 & 0x3F) << 6) |
                          (b3 & 0x3F);
            }
            return p + 4;
        }
    }
    if (out_cp) *out_cp = 0xFFFDu;
    return p + 1;
}

int kx_utf8_encode(kx_u32 cp, char *out)
{
    if (cp < 0x80u) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800u) {
        out[0] = (char)(0xC0u | (cp >> 6));
        out[1] = (char)(0x80u | (cp & 0x3Fu));
        return 2;
    }
    if (cp < 0x10000u) {
        out[0] = (char)(0xE0u | (cp >> 12));
        out[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[2] = (char)(0x80u | (cp & 0x3Fu));
        return 3;
    }
    if (cp <= 0x10FFFFu) {
        out[0] = (char)(0xF0u | (cp >> 18));
        out[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        out[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        out[3] = (char)(0x80u | (cp & 0x3Fu));
        return 4;
    }
    out[0] = '?';
    return 1;
}

int kx_utf8_to_utf16(const char *utf8, int byte_len, kx_u16 *out_w, size_t max_w)
{
    const char *p;
    const char *end;
    size_t n = 0;

    if (!utf8 || !out_w || max_w == 0) return 0;
    if (byte_len < 0) byte_len = (int)strlen(utf8);
    p = utf8;
    end = utf8 + byte_len;

    while (p < end && n + 1 < max_w) {
        kx_u32 cp = 0;
        p = kx_utf8_next(p, end, &cp);
        if (cp <= 0xFFFFu) {
            out_w[n++] = (kx_u16)cp;
        } else if (n + 2 < max_w) {
            cp -= 0x10000u;
            out_w[n++] = (kx_u16)(0xD800u + (cp >> 10));
            out_w[n++] = (kx_u16)(0xDC00u + (cp & 0x3FFu));
        } else {
            break;
        }
    }
    out_w[n] = 0;
    return (int)n;
}

int kx_utf8_prev_char(const char *s, int byte_pos)
{
    if (!s || byte_pos <= 0) return 0;
    byte_pos--;
    while (byte_pos > 0 && (((kx_u8)s[byte_pos]) & 0xC0) == 0x80) {
        byte_pos--;
    }
    return byte_pos;
}

kx_bool kx_utf8_has_hebrew(const char *utf8, int byte_len)
{
    const char *p;
    const char *end;

    if (!utf8) return KX_FALSE;
    if (byte_len < 0) byte_len = (int)strlen(utf8);
    p = utf8;
    end = utf8 + byte_len;

    while (p < end) {
        kx_u32 cp = 0;
        p = kx_utf8_next(p, end, &cp);
        if (cp >= 0x0590u && cp <= 0x05FFu) return KX_TRUE;
    }
    return KX_FALSE;
}

static kx_u8 ascii_lower_byte(kx_u8 c)
{
    if (c >= 'A' && c <= 'Z') return (kx_u8)(c + ('a' - 'A'));
    return c;
}

int kx_utf8_find_ci(const char *haystack, int hay_len,
                    const char *needle, int needle_len,
                    int start_off)
{
    int i;
    if (!haystack || !needle) return -1;
    if (hay_len < 0) hay_len = (int)strlen(haystack);
    if (needle_len < 0) needle_len = (int)strlen(needle);
    if (needle_len <= 0 || start_off < 0 || start_off + needle_len > hay_len) {
        return -1;
    }

    for (i = start_off; i <= hay_len - needle_len; i++) {
        int j = 0;
        while (j < needle_len) {
            if (ascii_lower_byte((kx_u8)haystack[i + j]) !=
                ascii_lower_byte((kx_u8)needle[j])) {
                break;
            }
            j++;
        }
        if (j == needle_len) {
            return i;
        }
    }
    return -1;
}

static const kx_u32 *get_hebrew_key_table(pal_key_t key, int *out_len)
{
    static const kx_u32 k1[] = { '.', ',', '?', '!', '-', '1', ':' };
    static const kx_u32 k2[] = { 0x05D0, 0x05D1, 0x05D2, '2' };                  /* א ב ג */
    static const kx_u32 k3[] = { 0x05D3, 0x05D4, 0x05D5, '3' };                  /* ד ה ו */
    static const kx_u32 k4[] = { 0x05D6, 0x05D7, 0x05D8, '4' };                  /* ז ח ט */
    static const kx_u32 k5[] = { 0x05D9, 0x05DB, 0x05DA, 0x05DC, '5' };          /* י כ ך ל */
    static const kx_u32 k6[] = { 0x05DE, 0x05DD, 0x05E0, 0x05DF, '6' };          /* מ ם נ ן */
    static const kx_u32 k7[] = { 0x05E1, 0x05E2, 0x05E4, 0x05E3, '7' };          /* ס ע פ ף */
    static const kx_u32 k8[] = { 0x05E6, 0x05E5, 0x05E7, 0x05E8, '8' };          /* צ ץ ק ר */
    static const kx_u32 k9[] = { 0x05E9, 0x05EA, '9' };                          /* ש ת */
    static const kx_u32 k0[] = { ' ', '0' };

    switch (key) {
    case PAL_KEY_1: *out_len = 7; return k1;
    case PAL_KEY_2: *out_len = 4; return k2;
    case PAL_KEY_3: *out_len = 4; return k3;
    case PAL_KEY_4: *out_len = 4; return k4;
    case PAL_KEY_5: *out_len = 5; return k5;
    case PAL_KEY_6: *out_len = 5; return k6;
    case PAL_KEY_7: *out_len = 5; return k7;
    case PAL_KEY_8: *out_len = 5; return k8;
    case PAL_KEY_9: *out_len = 3; return k9;
    case PAL_KEY_0: *out_len = 2; return k0;
    default: *out_len = 0; return NULL;
    }
}

static const char *get_english_key_str(pal_key_t key)
{
    switch (key) {
    case PAL_KEY_1: return ".,?!-1:";
    case PAL_KEY_2: return "abc2ABC";
    case PAL_KEY_3: return "def3DEF";
    case PAL_KEY_4: return "ghi4GHI";
    case PAL_KEY_5: return "jkl5JKL";
    case PAL_KEY_6: return "mno6MNO";
    case PAL_KEY_7: return "pqrs7PQRS";
    case PAL_KEY_8: return "tuv8TUV";
    case PAL_KEY_9: return "wxyz9WXYZ";
    case PAL_KEY_0: return " 0";
    default: return NULL;
    }
}

void kx_keypad_init(kx_keypad_input_t *ki, kx_ime_mode_t initial_mode)
{
    if (!ki) return;
    memset(ki, 0, sizeof(*ki));
    ki->mode = initial_mode;
    ki->last_key = PAL_KEY_NONE;
}

void kx_keypad_clear(kx_keypad_input_t *ki)
{
    if (!ki) return;
    ki->buf[0] = '\0';
    ki->len = 0;
    ki->last_key = PAL_KEY_NONE;
    ki->tap_idx = 0;
}

static kx_bool append_cp(kx_keypad_input_t *ki, kx_u32 cp)
{
    char tmp[8];
    int n = kx_utf8_encode(cp, tmp);
    if (ki->len + n >= (int)sizeof(ki->buf)) return KX_FALSE;
    ki->last_char_start = ki->len;
    memcpy(ki->buf + ki->len, tmp, (size_t)n);
    ki->len += n;
    ki->buf[ki->len] = '\0';
    return KX_TRUE;
}

kx_bool kx_keypad_handle_key(kx_keypad_input_t *ki, pal_key_t key, char ch, kx_u32 now_ms)
{
    kx_bool same_tap;
    kx_u32 cp = 0;

    if (!ki) return KX_FALSE;

    if (key == PAL_KEY_STAR) {
        ki->mode = (kx_ime_mode_t)(((int)ki->mode + 1) % 3);
        ki->last_key = PAL_KEY_NONE;
        return KX_TRUE;
    }

    if (key == PAL_KEY_HASH) {
        if (ki->len > 0) {
            ki->len = kx_utf8_prev_char(ki->buf, ki->len);
            ki->buf[ki->len] = '\0';
            ki->last_key = PAL_KEY_NONE;
            return KX_TRUE;
        }
        return KX_FALSE;
    }

    if (key == PAL_KEY_CHAR) {
        if (ch == '\b' || (kx_u8)ch == 0x7F) {
            if (ki->len > 0) {
                ki->len = kx_utf8_prev_char(ki->buf, ki->len);
                ki->buf[ki->len] = '\0';
                ki->last_key = PAL_KEY_NONE;
                return KX_TRUE;
            }
            return KX_FALSE;
        }
        if ((kx_u8)ch >= 32) {
            ki->last_key = PAL_KEY_NONE;
            return append_cp(ki, (kx_u8)ch);
        }
        return KX_FALSE;
    }

    if (key < PAL_KEY_0 || key > PAL_KEY_9) return KX_FALSE;

    if (ki->mode == KX_IME_DIGITS) {
        char d = (char)('0' + (int)(key - PAL_KEY_0));
        ki->last_key = PAL_KEY_NONE;
        return append_cp(ki, (kx_u8)d);
    }

    same_tap = (key == ki->last_key &&
                ki->len > ki->last_char_start &&
                (now_ms - ki->last_tick_ms) < 950u);

    if (ki->mode == KX_IME_HEBREW) {
        int tlen = 0;
        const kx_u32 *tbl = get_hebrew_key_table(key, &tlen);
        if (!tbl || tlen <= 0) return KX_FALSE;
        if (same_tap) {
            ki->tap_idx = (ki->tap_idx + 1) % tlen;
            ki->len = ki->last_char_start;
            ki->buf[ki->len] = '\0';
        } else {
            ki->tap_idx = 0;
        }
        cp = tbl[ki->tap_idx];
    } else {
        const char *str = get_english_key_str(key);
        int slen;
        if (!str) return KX_FALSE;
        slen = (int)strlen(str);
        if (same_tap) {
            ki->tap_idx = (ki->tap_idx + 1) % slen;
            ki->len = ki->last_char_start;
            ki->buf[ki->len] = '\0';
        } else {
            ki->tap_idx = 0;
        }
        cp = (kx_u8)str[ki->tap_idx];
    }

    ki->last_key = key;
    ki->last_tick_ms = now_ms;
    return append_cp(ki, cp);
}

const char *kx_keypad_mode_label(kx_ime_mode_t mode)
{
    switch (mode) {
    case KX_IME_HEBREW:  return "HEB";
    case KX_IME_ENGLISH: return "ABC";
    case KX_IME_DIGITS:  return "123";
    default:             return "TXT";
    }
}
