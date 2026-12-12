#ifndef PROTODUINO_REGEX_MATCH_H
#define PROTODUINO_REGEX_MATCH_H

#include "internal.h"

/* Identical execution flags and scalar predicates in both executors. */
static inline regex_status_t rx_prepare(regex_t *m, const regex_program_t *p,
                                        regex_thread_t *workspace, size_t bytes,
                                        uint8_t flags)
{
    if (!m || !p || !workspace) return REGEX_INVALID_ARGUMENT;
    if (!p->size || !p->states) return REGEX_BAD_PROGRAM;
    if (flags & ~((REGEX_CONF_SEARCH ? REGEX_SEARCH : 0) |
                  (REGEX_CONF_IGNORECASE ? REGEX_ICASE : 0)))
        return REGEX_UNSUPPORTED;
    size_t slots = bytes / sizeof(*workspace);
#if REGEX_CONF_BACKTRACK
    if (!slots) return REGEX_LIMIT;
    m->stack = workspace;
    m->capacity = slots < REGEX_CONF_BACKTRACK_FRAMES
                ? (uint16_t)slots : REGEX_CONF_BACKTRACK_FRAMES;
#else
    if (slots < 2u * p->states) return REGEX_LIMIT;
    m->current = workspace;
    m->next = workspace + p->states;
#endif
    m->program = *p;
    m->flags = flags;
    regex_reset(m);
    return REGEX_OK;
}

static bool equal(const regex_t *m, rune32_t r)
{
    rune32_t c = m->decoder.value;
#if REGEX_CONF_IGNORECASE
    if (m->flags & REGEX_ICASE)
        return rune32_tolower(c) == rune32_tolower(r);
#endif
    return c == r;
}

#if REGEX_CONF_CLASSES
static bool in_range(const regex_t *m, uint16_t at)
{
    rune32_t c = m->decoder.value;
    rune32_t lo = rx_value(&m->program, at);
#if REGEX_CONF_NAMED
    if (lo >= RX_PREDICATE) {
        uint8_t key = (uint8_t)(lo - RX_PREDICATE);
        bool digit = c >= '0' && c <= '9';
        bool ok;
        switch (key | 32) {
        case 'd': ok = digit; break;
        case 's': ok = rune32_isspace(c); break;
        default: ok = c == '_' || digit || rune32_isalpha(c); break;
        }
        return (key & 32) ? ok : !ok;
    }
#endif
    rune32_t hi = rx_value(&m->program, at + 3);
    if (lo == hi) return equal(m, lo);
    if (lo <= c && c <= hi) return true;
#if REGEX_CONF_IGNORECASE
    if (m->flags & REGEX_ICASE) {
        rune32_t lower = rune32_tolower(c), upper = rune32_toupper(c);
        return (lo <= lower && lower <= hi) || (lo <= upper && upper <= hi);
    }
#endif
    return false;
}
#endif

#endif
