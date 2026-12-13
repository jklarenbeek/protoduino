#include "internal.h"
#if REGEX_CONF_ENABLED

#if REGEX_CONF_DFA
static regex_status_t validate(regex_program_t *p, size_t size)
{
    if (size < RX_HEADER || rx_read(p, 0) != 'R' || rx_read(p, 1) != 'X' ||
        rx_read(p, 2) != RX_DFA_VERSION) return REGEX_BAD_PROGRAM;

    p->states = rx_read(p, 3);
    p->columns = rx_read(p, 4);
    p->prefix = rx_read(p, 5);
    uint16_t boundaries = rx_read(p, 6) | ((uint16_t)rx_read(p, 7) << 8);
    /* Check full-width lengths before using 16-bit offsets on AVR. */
    uint32_t matrix_end = RX_HEADER + p->prefix + (uint32_t)p->states * p->columns;
    uint32_t required = matrix_end + (uint32_t)boundaries * RX_BOUNDARY + rx_accept_bytes(p->states);
    if (!p->states || !p->columns || required > UINT16_MAX || required != size)
        return REGEX_BAD_PROGRAM;
#if REGEX_CONF_MAX_STATES < 255
    if (p->states > REGEX_CONF_MAX_STATES) return REGEX_LIMIT;
#endif
#if REGEX_CONF_DFA_SPARSE
    p->boundaries = boundaries;
#else
    if (boundaries) return REGEX_UNSUPPORTED;
#endif
    uint16_t at = RX_HEADER;
    for (; at < RX_HEADER + p->prefix; ++at)
        if (rx_read(p, at) >= p->columns) return REGEX_BAD_PROGRAM;
    for (; at < (uint16_t)matrix_end; ++at)
        if (rx_read(p, at) >= p->states) return REGEX_BAD_PROGRAM;

#if REGEX_CONF_DFA_SPARSE
    rune32_t last = p->prefix;
    for (uint16_t i = 0; i < boundaries; ++i, at += RX_BOUNDARY) {
        rune32_t r = rx_value(p, at);
        if (r <= last || !rune32_isvalid(r) || rx_read(p, at + 3) >= p->columns)
            return REGEX_BAD_PROGRAM;
        last = r;
    }
#endif
    uint8_t bits = p->states & 7;
    if (bits && rx_read(p, size - 1) >> bits) return REGEX_BAD_PROGRAM;
    p->size = (uint16_t)size;
    return REGEX_OK;
}
#else
/* Validate once before publishing a program. Never trust a feature mask
 * to justify executing a disabled opcode. */
static regex_status_t validate(regex_program_t *p, size_t size)
{
    if (size < RX_HEADER || rx_read(p, 0) != 'R' || rx_read(p, 1) != 'X' ||
        rx_read(p, 2) != 1)
        return REGEX_BAD_PROGRAM;

    uint8_t n = rx_read(p, 3), ranges = rx_read(p, 4), required = 0;
    p->states = n;
    p->start = rx_read(p, 5);
    p->groups = rx_read(p, 6);
    uint8_t features = rx_read(p, 7);
    if (p->start >= n || size != rx_range(p, ranges))
        return REGEX_BAD_PROGRAM;
#if REGEX_CONF_MAX_STATES < 255
    if (n > REGEX_CONF_MAX_STATES)
        return REGEX_LIMIT;
#endif
#if !REGEX_CONF_BACKREF
    if (features & RX_REF) return REGEX_UNSUPPORTED;
#endif
    if (p->groups > REGEX_CONF_CAPTURES)
        return REGEX_LIMIT;

    bool accept = false;
    for (uint8_t i = 0; i < n; ++i) {
        uint16_t at = rx_instruction(i);
        uint8_t op = rx_read(p, at);
        if (op != RX_ACCEPT && rx_read(p, at + 1) >= n)
            return REGEX_BAD_PROGRAM;
        rune32_t arg = rx_value(p, at + 2);
        switch (op) {
        case RX_ACCEPT: accept = true; break;
        case RX_ANY: case RX_BEGIN: case RX_END: case RX_JUMP: break;
        case RX_LITERAL:
            if (!rune32_isvalid(arg)) return REGEX_BAD_PROGRAM;
            break;
        case RX_CHOICE: case RX_LOOP:
            required |= op == RX_CHOICE ? RX_ALT : RX_REPEAT;
            if (arg >= n) return REGEX_BAD_PROGRAM;
            break;
        case RX_CLASS: {
            uint8_t first = rx_read(p, at + 2), count = rx_read(p, at + 3);
            if (!count || first + count > ranges || rx_read(p, at + 4) > 1)
                return REGEX_BAD_PROGRAM;
            required |= RX_CLASSES;
            break;
        }
        case RX_TAG:
            if (arg < 2 || arg / 2 > p->groups) return REGEX_BAD_PROGRAM;
            required |= RX_SAVE;
            break;
#if REGEX_CONF_BACKREF
        case RX_BACKREF:
            if (!arg || arg > p->groups) return REGEX_BAD_PROGRAM;
            required |= RX_REF;
            break;
#endif
        default: return REGEX_BAD_PROGRAM;
        }
    }
    for (uint8_t i = 0; i < ranges; ++i) {
        uint16_t at = rx_range(p, i);
        rune32_t lo = rx_value(p, at), hi = rx_value(p, at + 3);
        if (lo >= RX_PREDICATE && rx_named(lo - RX_PREDICATE) && lo == hi)
            required |= RX_NAMED;
        else if (!rune32_isvalid(lo) || !rune32_isvalid(hi) || lo > hi)
            return REGEX_BAD_PROGRAM;
    }
    if (!accept || required != features)
        return REGEX_BAD_PROGRAM;
#if REGEX_CONF_BACKREF
    if ((required & RX_REF) && !(required & RX_SAVE)) return REGEX_BAD_PROGRAM;
#endif
    const unsigned enabled = (REGEX_CONF_CLASSES ? RX_CLASSES : 0)
        | (REGEX_CONF_NAMED ? RX_NAMED : 0)
        | (REGEX_CONF_ALTERNATION ? RX_ALT : 0)
        | (REGEX_CONF_REPEAT ? RX_REPEAT : 0)
        | (REGEX_CONF_CAPTURES ? RX_SAVE : 0)
        | (REGEX_CONF_BACKREF ? RX_REF : 0);
    if (required & ~enabled)
        return REGEX_UNSUPPORTED;
    p->size = (uint16_t)size;
    return REGEX_OK;
}
#endif

regex_status_t regex_open(regex_program_t *p, const uint8_t *bytes, size_t size)
{
    if (!p || !bytes) return REGEX_INVALID_ARGUMENT;
    *p = (regex_program_t){ .bytes = bytes };
    return validate(p, size);
}

#ifdef __AVR__
#ifdef RAMPZ
regex_status_t regex_open_far(regex_program_t *p, uint_farptr_t flash, size_t size)
{
    if (!p) return REGEX_INVALID_ARGUMENT;
    /* A generated header usually ends up low in flash. Use near reads
     * only if the entire program fits in the first 64 KiB. */
    *p = (regex_program_t){ .bytes = (const uint8_t *)(uintptr_t)flash, .flash = flash,
                            .in_flash = flash + size <= 0x10000UL ? 1 : 2 };
#else
regex_status_t regex_open_near(regex_program_t *p, const uint8_t *flash, size_t size)
{
    if (!p) return REGEX_INVALID_ARGUMENT;
    *p = (regex_program_t){ .bytes = flash, .in_flash = 1 };
#endif
    return validate(p, size);
}
#endif
#endif
