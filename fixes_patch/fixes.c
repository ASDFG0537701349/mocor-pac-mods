#include <stdint.h>
#include <stddef.h>

#define FN_SCI_GetTickCount ((uint32_t (*)(void))(0x880a1d64u | 1u))
#define FN_SmsSend1         ((uint32_t (*)(void *, uint32_t, uint32_t, uint32_t))(0x88e36c94u | 1u))
#define FN_SmsSend2         ((uint32_t (*)(void *, uint32_t, uint32_t, uint32_t))(0x88ee7aecu | 1u))
#define FN_SmsAlertOrig     ((void (*)(void *, uint32_t))(0x88e2da50u | 1u))
#define FN_SmsGetSelText    ((int (*)(void *, uint16_t **, uint32_t *))(0x88f9b198u | 1u))
#define FN_SmsCallOrContact ((void (*)(void *, uint32_t))(0x88fa21d8u | 1u))
#define FN_BtCheckSco       ((uint32_t (*)(void))(0x880168e0u | 1u))

/* Keep in .data (zero-initialized explicitly) so cave file image initializes deterministically. */
static void    *g_last_send_ctx  = 0;
static uint32_t g_last_send_tick = 0;

static void record_send_success(void *ctx) {
    g_last_send_ctx  = ctx;
    g_last_send_tick = FN_SCI_GetTickCount();
}

uint32_t SmsSendWrap1(void *ctx, uint32_t a1, uint32_t a2, uint32_t a3) {
    uint32_t ret = FN_SmsSend1(ctx, a1, a2, a3);
    if (ret == 1u) {
        record_send_success(ctx);
    }
    return ret;
}

uint32_t SmsSendWrap2(void *ctx, uint32_t a1, uint32_t a2, uint32_t a3) {
    uint32_t ret = FN_SmsSend2(ctx, a1, a2, a3);
    if (ret == 1u) {
        record_send_success(ctx);
    }
    return ret;
}

void SmsAlertHook(void *ctx, uint32_t str_id) {
    /* 0x13 = "Message is empty". Suppress duplicate trigger immediately after send=1. */
    if (str_id == 0x13u && ctx != 0 && ctx == g_last_send_ctx) {
        uint32_t now = FN_SCI_GetTickCount();
        if ((uint32_t)(now - g_last_send_tick) < 1500u) {
            g_last_send_ctx = 0;
            return;
        }
    }
    FN_SmsAlertOrig(ctx, str_id);
}

static int is_ascii_digit(uint16_t ch) {
    return ch >= (uint16_t)'0' && ch <= (uint16_t)'9';
}

/*
 * Scan UTF-16LE message text for a phone number (>= 7 digits).
 * Accepts optional leading '+' and '-' / space separators between digits.
 * Writes NUL-terminated ASCII number into out[0..cap-1] if out != NULL.
 * Returns number of extracted characters (>= 5) or 0 if none found.
 */
static uint32_t extract_phone_utf16(const uint16_t *w, uint32_t wlen, char *out, uint32_t cap) {
    if (!w || wlen < 7u) return 0;

    for (uint32_t i = 0; i < wlen; i++) {
        uint16_t ch = w[i];
        int has_plus = (ch == (uint16_t)'+');
        if (!has_plus && !is_ascii_digit(ch)) continue;
        if (has_plus && (i + 1u >= wlen || !is_ascii_digit(w[i + 1u]))) continue;

        char buf[40];
        uint32_t blen = 0;
        uint32_t digits = 0;
        uint32_t j = i;

        if (has_plus) {
            buf[blen++] = '+';
            j++;
        }

        while (j < wlen && blen + 1u < sizeof(buf)) {
            uint16_t c = w[j];
            if (is_ascii_digit(c)) {
                buf[blen++] = (char)c;
                digits++;
                j++;
            } else if ((c == (uint16_t)'-' || c == (uint16_t)' ' || c == 0x200Eu || c == 0x200Fu) &&
                       digits > 0 && j + 1u < wlen && is_ascii_digit(w[j + 1u])) {
                j++;
            } else {
                break;
            }
        }

        if (digits >= 7u && digits <= 20u) {
            if (out && cap > 0) {
                uint32_t copy_n = (blen < cap - 1u) ? blen : (cap - 1u);
                for (uint32_t k = 0; k < copy_n; k++) out[k] = buf[k];
                out[copy_n] = '\0';
            }
            return blen;
        }

        i = (j > i) ? (j - 1u) : i;
    }
    return 0;
}

uint32_t SmsOptCheckHelper(uint8_t *ctx) {
    uint16_t tag = *(volatile uint16_t *)(ctx + 0x15cu);
    if (tag != 0x3a41u) return tag;

    uint16_t *wptr = 0;
    uint32_t  wlen = 0;
    if (FN_SmsGetSelText(ctx, &wptr, &wlen) && extract_phone_utf16(wptr, wlen, 0, 0) > 0u) {
        return 0u; /* Allow Call / Save Contact options when selected message contains a number */
    }
    return tag;
}

void SmsCallOrContactHook(uint8_t *ctx, uint32_t is_contact) {
    uint16_t *wptr = 0;
    uint32_t  wlen = 0;
    char      extracted[40];

    if (FN_SmsGetSelText(ctx, &wptr, &wlen) &&
        extract_phone_utf16(wptr, wlen, extracted, sizeof(extracted)) > 0u) {
        volatile uint16_t *ptag = (volatile uint16_t *)(ctx + 0x15cu);
        volatile uint8_t  *pnum = (volatile uint8_t  *)(ctx + 0x174u);

        uint16_t saved_tag = *ptag;
        uint8_t  saved_num[44];
        for (uint32_t i = 0; i < 44u; i++) saved_num[i] = pnum[i];

        *ptag = 0u;
        uint32_t i = 0;
        while (extracted[i] && i < 39u) {
            pnum[i] = (uint8_t)extracted[i];
            i++;
        }
        pnum[i] = 0u;

        FN_SmsCallOrContact(ctx, is_contact);

        *ptag = saved_tag;
        for (uint32_t k = 0; k < 44u; k++) pnum[k] = saved_num[k];
        return;
    }

    FN_SmsCallOrContact(ctx, is_contact);
}

uint32_t BtCheckScoOrA2dp(void) {
    if (FN_BtCheckSco()) return 1u;
    uint32_t a2dp_timer = *(volatile uint32_t *)(0x8171aeecu + 0x3cu);
    return (a2dp_timer != 0u) ? 1u : 0u;
}
