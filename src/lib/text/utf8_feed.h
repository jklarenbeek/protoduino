#ifndef PROTODUINO_UTF8_FEED_H
#define PROTODUINO_UTF8_FEED_H

#include "utf8.h"

/* One scalar in flight. A zero-initialized decoder starts at a boundary.
 * Unlike a C string decoder this accepts U+0000. Never reads ahead or
 * retains an input pointer. At end of input, need != 0 means truncation. */
typedef struct {
    rune32_t value;
    uint8_t need;
    uint8_t lo, hi;
} utf8_feed_t;

/* Shared with whole-span validation. Only the first continuation needs
 * special bounds for overlong forms, surrogates and values above U+10FFFF.
 * The caller has already excluded ASCII. */
static inline uint8_t utf8_continuations(uint8_t b)
{
    if (b < 0xc2 || b > 0xf4) return 0;
    return b < 0xe0 ? 1 : b < 0xf0 ? 2 : 3;
}

static inline uint8_t utf8_first_lo(uint8_t b)
{
    return b == 0xe0 ? 0xa0 : b == 0xf0 ? 0x90 : 0x80;
}

static inline uint8_t utf8_first_hi(uint8_t b)
{
    return b == 0xed ? 0x9f : b == 0xf4 ? 0x8f : 0xbf;
}

/* Validation-only streams need no rune accumulator. Keep the lead byte
 * until the first continuation, then use the ordinary 0x80..0xbf range.
 * The return values and end-of-stream need check match utf8_feed_byte. */
typedef struct {
    uint8_t need, lead;
} utf8_validator_t;

static inline int8_t utf8_validate_byte(utf8_validator_t *v, uint8_t b)
{
    if (!v->need) {
        if (b < 0x80) return UTF8_RET_SUCCESS;
        v->lead = b;
        v->need = utf8_continuations(b);
        return v->need ? UTF8_RET_INCOMPLETE : UTF8_RET_CORRUPT;
    }
    if (b < utf8_first_lo(v->lead) || b > utf8_first_hi(v->lead)) {
        v->need = 0;
        return UTF8_RET_CORRUPT;
    }
    v->lead = 0;
    return --v->need ? UTF8_RET_INCOMPLETE : UTF8_RET_SUCCESS;
}

static inline int8_t utf8_feed_byte(utf8_feed_t *d, uint8_t b)
{
    if (d->need) {
        if (b < d->lo || b > d->hi) {
            d->need = 0;
            return UTF8_RET_CORRUPT;
        }
        d->value = (d->value << 6) | (b & 63u);
        d->lo = 0x80;
        d->hi = 0xbf;
        return --d->need ? UTF8_RET_INCOMPLETE : UTF8_RET_SUCCESS;
    }
    if (b < 0x80) {
        d->value = b;
        return UTF8_RET_SUCCESS;
    }
    d->need = utf8_continuations(b);
    if (!d->need)
        return UTF8_RET_CORRUPT;
    d->value = b & (0x3fu >> d->need);
    d->lo = utf8_first_lo(b);
    d->hi = utf8_first_hi(b);
    return UTF8_RET_INCOMPLETE;
}

#endif
