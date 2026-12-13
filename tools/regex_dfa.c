/* Host-only subset construction for boolean, case-sensitive full matches.
 * The parser and RX1 validator are the same ones used on the target. */
#include "regex_dfa.h"
#include <lib/text/regex/internal.h>
#include <stdlib.h>
#include <string.h>

/* Each literal and each class range contributes at most two cuts. */
enum { MAX_CUTS = 1 + 2 * (255 + 255) };
typedef struct { uint8_t bits[32]; } set_t;
typedef struct { set_t live; bool accept; } state_t;
typedef struct { rune32_t first; uint8_t column; } interval_t;

/* Reused by the single-threaded host tool. No construction scratch is
 * linked into a sketch. Columns are transposed until the final encoding. */
static state_t states[255];
static rune32_t cuts[MAX_CUTS];
static set_t predicates[MAX_CUTS];
static uint8_t transitions[MAX_CUTS][255];
static interval_t intervals[MAX_CUTS];

static bool has(const set_t *s, unsigned pc)
{
    return (s->bits[pc >> 3] >> (pc & 7)) & 1;
}

static void add(set_t *s, unsigned pc)
{
    s->bits[pc >> 3] |= 1u << (pc & 7);
}

static void push(set_t *seen, uint8_t *stack, unsigned *n, uint8_t pc)
{
    if (!has(seen, pc)) {
        add(seen, pc);
        stack[(*n)++] = pc;
    }
}

/* A consuming step cannot cross '$'. EOF can cross it, but cannot take
 * a consuming step. At the empty record both assertions can be true.
 * Visit each PC once per closure, including in nullable repeat cycles. */
static void closure(const regex_program_t *p, const set_t *seeds, bool start,
                    bool eof, state_t *out)
{
    set_t seen = *seeds;
    uint8_t stack[255];
    unsigned n = 0;
    for (unsigned pc = 0; pc < p->states; ++pc)
        if (has(seeds, pc)) stack[n++] = pc;
    while (n) {
        uint8_t pc = stack[--n];
        const uint8_t *ins = p->bytes + rx_instruction(pc);
        switch (ins[0]) {
        case RX_ACCEPT:
            if (eof) out->accept = true;
            continue;
        case RX_LITERAL: case RX_ANY: case RX_CLASS:
            if (!eof) add(&out->live, pc);
            continue;
        case RX_BEGIN: if (!start) continue; break;
        case RX_END: if (!eof) continue; break;
        case RX_LOOP: case RX_CHOICE:
            push(&seen, stack, &n, ins[2]);
            break;
        case RX_JUMP: break;
        }
        push(&seen, stack, &n, ins[1]);
    }
}

/* States with identical consuming PCs and EOF decisions have identical
 * futures. No ordered paths or capture histories are needed here. */
static int intern(const regex_program_t *p, const set_t *seeds, bool start,
                  unsigned *count, unsigned limit)
{
    state_t next = {0};
    closure(p, seeds, start, false, &next);
    closure(p, seeds, start, true, &next);
    for (unsigned i = 0; i < *count; ++i)
        if (next.accept == states[i].accept &&
            !memcmp(&next.live, &states[i].live, sizeof(set_t))) return (int)i;
    if (*count >= limit) return -1;
    states[*count] = next;
    return (int)(*count)++;
}

static void cut(unsigned *count, rune32_t value)
{
    /* The decoder cannot produce a surrogate. */
    if (value >= 0xd800 && value < 0xe000) value = 0xe000;
    if (value < RX_PREDICATE) cuts[(*count)++] = value;
}

static int compare(const void *a, const void *b)
{
    rune32_t x = *(const rune32_t *)a, y = *(const rune32_t *)b;
    return (x > y) - (x < y);
}

static bool accepts(const regex_program_t *p, uint16_t at, rune32_t value)
{
    const uint8_t *ins = p->bytes + at;
    if (ins[0] == RX_ANY) return true;
    if (ins[0] == RX_LITERAL) return value == rx_value(p, at + 2);
    if (ins[0] != RX_CLASS) return false;
    for (unsigned j = 0; j < ins[3]; ++j) {
        uint16_t r = rx_range(p, ins[2] + j);
        if (rx_value(p, r) <= value && value <= rx_value(p, r + 3))
            return !ins[4];
    }
    return ins[4] != 0;
}

static unsigned partition(const regex_program_t *p)
{
    unsigned n = 0;
    cut(&n, 0);
    for (unsigned i = 0; i < p->states; ++i) {
        uint16_t at = rx_instruction(i);
        if (p->bytes[at] == RX_LITERAL) {
            rune32_t r = rx_value(p, at + 2);
            cut(&n, r);
            cut(&n, r + 1);
        }
    }
    for (unsigned i = 0; i < p->bytes[4]; ++i) {
        uint16_t at = rx_range(p, i);
        cut(&n, rx_value(p, at));
        cut(&n, rx_value(p, at + 3) + 1);
    }
    qsort(cuts, n, sizeof(*cuts), compare);
    unsigned total = 0;
    for (unsigned i = 0; i < n; ++i) {
        if (i && cuts[i] == cuts[i - 1]) continue;
        cuts[total] = cuts[i];
        predicates[total] = (set_t){0};
        for (unsigned pc = 0; pc < p->states; ++pc)
            if (accepts(p, rx_instruction(pc), cuts[i])) add(&predicates[total], pc);
        ++total;
    }
    return total;
}

const char *regex_generate_dfa(const regex_program_t *p, uint8_t *output,
                               unsigned max_states, size_t max_bytes, size_t *size)
{
    if (!max_states || max_states > 255 || !max_bytes || max_bytes > UINT16_MAX)
        return "invalid DFA limits";
    if (p->bytes[7] & (RX_NAMED | RX_SAVE | RX_REF))
        return "DFA does not support named classes, captures or references";

    unsigned n = partition(p), count = 0;
    set_t first = {0};
    add(&first, p->start);
    intern(p, &first, true, &count, max_states);
    /* Iterate the growing list of reachable subsets, including the empty
     * sink if reachable. The cap applies before allocating each state. */
    for (unsigned row = 0; row < count; ++row) {
        for (unsigned i = 0; i < n; ++i) {
            set_t seeds = {0};
            for (unsigned pc = 0; pc < p->states; ++pc)
                if (has(&states[row].live, pc) && has(&predicates[i], pc))
                    add(&seeds, p->bytes[rx_instruction(pc) + 1]);
            int id = intern(p, &seeds, false, &count, max_states);
            if (id < 0) return "DFA state limit exceeded";
            transitions[i][row] = (uint8_t)id;
        }
    }

    /* Merge by actual destinations on reachable rows, even for disjoint
     * intervals and different predicates. Drop redundant adjacent cuts. */
    unsigned representative[255], columns = 0, runs = 0;
    for (unsigned i = 0; i < n; ++i) {
        unsigned c = 0;
        while (c < columns && memcmp(transitions[i], transitions[representative[c]], count)) ++c;
        if (c == columns) {
            if (columns == 255) return "DFA exceeds 255 distinct input columns";
            representative[columns++] = i;
        }
        if (!runs || intervals[runs - 1].column != c)
            intervals[runs++] = (interval_t){cuts[i], (uint8_t)c};
    }

    /* Use the longest direct prefix ending on a real boundary that fits
     * the byte cap. A tight budget can leave the entire map sparse. */
    size_t fixed = RX_HEADER + count * columns + rx_accept_bytes(count);
    unsigned split = 0;
    *size = 0;
    for (unsigned i = 0; i < runs && intervals[i].first <= 255; ++i) {
        size_t bytes = fixed + intervals[i].first + RX_BOUNDARY * (runs - i - 1);
        if (bytes <= max_bytes) {
            split = i;
            *size = bytes;
        }
    }
    if (!*size) return "DFA byte limit exceeded";

    unsigned prefix = intervals[split].first, boundaries = runs - split - 1;
    uint8_t header[RX_HEADER] = {'R', 'X', RX_DFA_VERSION, count, columns,
                                 prefix, boundaries, boundaries >> 8};
    memcpy(output, header, RX_HEADER);
    uint8_t *dst = output + RX_HEADER;
    /* Rotate the columns so the implicit interval uses column zero. */
    unsigned base = intervals[split].column;
    for (unsigned i = 0; i < split; ++i) {
        unsigned length = intervals[i + 1].first - intervals[i].first;
        memset(dst, (intervals[i].column + columns - base) % columns, length);
        dst += length;
    }
    for (unsigned row = 0; row < count; ++row)
        for (unsigned c = 0; c < columns; ++c)
            *dst++ = transitions[representative[(c + base) % columns]][row];
    for (unsigned i = split + 1; i < runs; ++i) {
        rune32_t r = intervals[i].first;
        *dst++ = r;
        *dst++ = r >> 8;
        *dst++ = r >> 16;
        *dst++ = (intervals[i].column + columns - base) % columns;
    }
    memset(dst, 0, rx_accept_bytes(count));
    for (unsigned i = 0; i < count; ++i)
        if (states[i].accept) dst[i >> 3] |= 1u << (i & 7);
    return NULL;
}
