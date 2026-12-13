#ifndef PROTODUINO_TEXT_RECORDS_H
#define PROTODUINO_TEXT_RECORDS_H

#include <stddef.h>
#include <string.h>
#include "utf8_feed.h"

/* Inspect a nonempty borrowed span. Pass NULL for a single ASCII delimiter,
 * or a zero-initialized byte for LF with optional CR. A CR must leave even
 * a one-byte ring before the next byte can tell us whether it was payload.
 * A consumer may yield before accepting any part, including the delimiter. */
typedef enum {
    TEXT_RECORD_DATA, TEXT_RECORD_HOLD_CR, TEXT_RECORD_SAVED_CR, TEXT_RECORD_END
} text_record_kind_t;

typedef struct {
    const uint8_t *data;
    size_t length;
    text_record_kind_t kind;
} text_record_part_t;

static inline text_record_part_t text_record_peek(const uint8_t *data, size_t n,
                                                   uint8_t delimiter, const uint8_t *cr)
{
    text_record_part_t part = {data, n, TEXT_RECORD_DATA};
    if (cr) {
        if (!n) return part;
        if (*cr && *data != '\n') {
            part.data = cr;
            part.length = 1;
            part.kind = TEXT_RECORD_SAVED_CR;
            return part;
        }
        size_t i = 0;
        while (i < n && data[i] != '\r' && data[i] != '\n') ++i;
        part.length = i;
    } else {
        const uint8_t *sep = n ? (const uint8_t *)memchr(data, delimiter, n) : NULL;
        if (!sep) return part;
        part.length = (size_t)(sep - data);
    }
    if (!part.length) {
        part.kind = cr && *data == '\r' ? TEXT_RECORD_HOLD_CR : TEXT_RECORD_END;
        part.length = 1;
    }
    return part;
}

/* Return only the bytes to release from the source. Accepting a saved CR
 * consumes no new input. A zero-byte retry preserves all state. */
static inline size_t text_record_advance(text_record_part_t part, size_t used, uint8_t *cr)
{
    if (cr && used) {
        *cr = part.kind == TEXT_RECORD_HOLD_CR ? '\r' : 0;
        if (part.kind == TEXT_RECORD_SAVED_CR) return 0;
    }
    return used;
}

typedef enum {
    UTF8_RECORD_MORE, UTF8_RECORD_END, UTF8_RECORD_INVALID, UTF8_RECORD_LIMIT
} utf8_record_status_t;

typedef struct {
    size_t length;
    utf8_validator_t validator;
    uint8_t cr, status;
} utf8_record_t;

/* A zero-initialized reader is ready. Reset explicitly when abandoning a
 * stream. Resume only at a known record boundary. */
static inline void utf8_record_reset(utf8_record_t *r)
{
    r->validator.need = 0;
    r->length = 0;
    r->cr = 0;
    r->status = UTF8_RECORD_MORE;
}

/* Consume at most n bytes through the first LF or CRLF. Pass NULL for out
 * to validate/count in place. Otherwise keep the same writable buffer and
 * byte limit until a boundary. Only END commits out[0..length), without a
 * terminator. Report one error at the delimiter, then recover automatically. */
static inline utf8_record_status_t utf8_record_feed(utf8_record_t *r,
    const uint8_t *data, size_t n, size_t *used, uint8_t *out, size_t limit)
{
    *used = 0;
    if (r->status == UTF8_RECORD_END) utf8_record_reset(r);
    while (*used < n) {
        text_record_part_t part = text_record_peek(data + *used, n - *used, '\n', &r->cr);
        if (part.kind == TEXT_RECORD_END) {
            ++*used;
            utf8_record_status_t result = (utf8_record_status_t)r->status;
            if (result == UTF8_RECORD_MORE)
                result = r->validator.need ? UTF8_RECORD_INVALID : UTF8_RECORD_END;
            r->status = UTF8_RECORD_END;
            return result;
        }
        if (part.kind != TEXT_RECORD_HOLD_CR && r->status == UTF8_RECORD_MORE) {
            for (size_t i = 0; i < part.length; ++i) {
                if (r->length >= limit) {
                    r->status = UTF8_RECORD_LIMIT;
                    break;
                }
                uint8_t byte = part.data[i];
                if (utf8_validate_byte(&r->validator, byte) == UTF8_RET_CORRUPT) {
                    r->status = UTF8_RECORD_INVALID;
                    break;
                }
                if (out) out[r->length] = byte;
                ++r->length;
            }
        }
        *used += text_record_advance(part, part.length, &r->cr);
    }
    return UTF8_RECORD_MORE;
}

#endif
