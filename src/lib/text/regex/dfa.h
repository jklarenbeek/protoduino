#ifndef PROTODUINO_REGEX_DFA_H
#define PROTODUINO_REGEX_DFA_H

#include "internal.h"

/* A turn pays one unit per byte, sparse boundary comparison or transition.
 * hi == 0 requests another byte. Otherwise [lo, hi) is the set of possible
 * interval indices for the completed scalar. A yield never borrows input. */
static regex_status_t run(regex_t *m, const uint8_t *input, size_t len,
                          size_t *used, uint16_t *budget, bool finish)
{
    const regex_program_t *p = &m->program;
    *used = 0;
    if (m->status != REGEX_OK) return (regex_status_t)m->status;
    while (*budget) {
        if (!m->hi && *used == len && !finish) return REGEX_NEED_INPUT;
        --*budget;
        if (!m->hi) {
            if (finish) {
                if (m->decoder.need) return REGEX_INVALID_UTF8;
                uint16_t at = p->size - rx_accept_bytes(p->states) + (m->state >> 3);
                return rx_read(p, at) & (1u << (m->state & 7)) ? REGEX_MATCH : REGEX_NO_MATCH;
            }
            if (m->length == UINT32_MAX - 1) return REGEX_LIMIT;
            ++m->length;
            int8_t rc = utf8_feed_byte(&m->decoder, input[(*used)++]);
            if (rc == UTF8_RET_CORRUPT) return REGEX_INVALID_UTF8;
            if (rc == UTF8_RET_INCOMPLETE) continue;
#if REGEX_CONF_DFA_SPARSE
            m->lo = 0;
            m->hi = m->decoder.value < p->prefix ? 1 : p->boundaries + 1;
        } else if (m->hi - m->lo > 1) {
            uint16_t mid = (m->lo + m->hi) / 2;
            uint16_t at = rx_boundaries(p) + RX_BOUNDARY * (mid - 1);
            if (m->decoder.value < rx_value(p, at)) m->hi = mid;
            else m->lo = mid;
#else
            m->hi = 1;
#endif
        } else {
            uint8_t column = 0;
            if (m->decoder.value < p->prefix)
                column = rx_read(p, RX_HEADER + (uint8_t)m->decoder.value);
#if REGEX_CONF_DFA_SPARSE
            else if (m->lo)
                column = rx_read(p, rx_boundaries(p) + RX_BOUNDARY * m->lo - 1);
#endif
            uint16_t row = RX_HEADER + p->prefix + (uint16_t)m->state * p->columns;
            m->state = rx_read(p, row + column);
            m->hi = 0;
        }
    }
    return REGEX_YIELD;
}

#endif
