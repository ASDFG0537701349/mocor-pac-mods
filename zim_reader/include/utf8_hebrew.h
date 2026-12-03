#ifndef UTF8_HEBREW_H
#define UTF8_HEBREW_H

#include "kiwix_types.h"
#include "pal.h"

/*
 * UTF-8 / UTF-16 & Feature-Phone Keypad Multi-Tap Utilities
 */

const char *kx_utf8_next(const char *p, const char *end, kx_u32 *out_cp);
int         kx_utf8_encode(kx_u32 cp, char *out);
int         kx_utf8_to_utf16(const char *utf8, int byte_len, kx_u16 *out_w, size_t max_w);
int         kx_utf8_prev_char(const char *s, int byte_pos);
kx_bool     kx_utf8_has_hebrew(const char *utf8, int byte_len);

/* Case-insensitive ASCII + exact UTF-8 substring search (returns byte offset or -1) */
int         kx_utf8_find_ci(const char *haystack, int hay_len,
                            const char *needle, int needle_len,
                            int start_off);

/* Multi-tap keypad input modes */
typedef enum {
    KX_IME_HEBREW = 0,
    KX_IME_ENGLISH = 1,
    KX_IME_DIGITS = 2
} kx_ime_mode_t;

typedef struct {
    char          buf[128];
    int           len;
    kx_ime_mode_t mode;
    pal_key_t     last_key;
    int           tap_idx;
    int           last_char_start;
    kx_u32        last_tick_ms;
} kx_keypad_input_t;

void        kx_keypad_init(kx_keypad_input_t *ki, kx_ime_mode_t initial_mode);
void        kx_keypad_clear(kx_keypad_input_t *ki);
kx_bool     kx_keypad_handle_key(kx_keypad_input_t *ki, pal_key_t key, char ch, kx_u32 now_ms);
const char *kx_keypad_mode_label(kx_ime_mode_t mode);

#endif /* UTF8_HEBREW_H */
