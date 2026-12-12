#ifndef PROTODUINO_REGEX_INTERNAL_H
#define PROTODUINO_REGEX_INTERNAL_H

#include "regex.h"
#if REGEX_CONF_ENABLED
/* RX version 1. All offsets are byte offsets, independent of CPU alignment.
 * Header: magic, version, states, ranges, entry, groups, required features.
 * Instruction: opcode, next, 24-bit operand. Branches prefer operand to next.
 * A class operand is (first range, count, negate). Each range is two u24s. */
enum {
    RX_HEADER = 8, RX_INST = 5, RX_RANGE = 6, RX_NONE = 255,
    RX_CLASSES = 1, RX_NAMED = 2, RX_ALT = 4, RX_REPEAT = 8, RX_SAVE = 16,
    RX_REF = 32
};
enum {
    RX_ACCEPT, RX_LITERAL, RX_ANY, RX_BEGIN, RX_END, RX_JUMP,
    RX_CHOICE, RX_LOOP, RX_CLASS, RX_TAG, RX_BACKREF
};

/* Above Unicode's maximum. Encodes the ASCII letter of a class escape. */
#define RX_PREDICATE 0x110000UL

static CC_ALWAYS_INLINE uint8_t rx_read(const regex_program_t *p, uint16_t at)
{
#ifdef __AVR__
    if (p->in_flash) {
#ifdef RAMPZ
        if (p->in_flash == 2) return pgm_read_byte_far(p->flash + at);
#endif
        return pgm_read_byte(p->bytes + at);
    }
#endif
    return p->bytes[at];
}

static inline rune32_t rx_value(const regex_program_t *p, uint16_t at)
{
#ifdef __AVR__
    if (p->in_flash == 1)
        return pgm_read_word(p->bytes + at) | ((rune32_t)pgm_read_byte(p->bytes + at + 2) << 16);
#ifdef RAMPZ
    if (p->in_flash == 2)
        return pgm_read_word_far(p->flash + at) | ((rune32_t)pgm_read_byte_far(p->flash + at + 2) << 16);
#endif
#endif
    return p->bytes[at] | ((rune32_t)p->bytes[at + 1] << 8)
                        | ((rune32_t)p->bytes[at + 2] << 16);
}

static inline uint16_t rx_instruction(uint8_t pc)
{
    return RX_HEADER + RX_INST * pc;
}

static inline uint16_t rx_range(const regex_program_t *p, uint8_t index)
{
    return rx_instruction(p->states) + RX_RANGE * index;
}

static inline bool rx_named(rune32_t c)
{
    return c == 'd' || c == 'D' || c == 'w' || c == 'W' || c == 's' || c == 'S';
}
#endif
#endif
