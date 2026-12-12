#include "internal.h"
#if REGEX_CONF_ENABLED && REGEX_CONF_COMPILE
#include <string.h>

/* Iterative Thompson construction. Instructions grow from the front of
 * storage and class ranges from the back. Unresolved next fields form a
 * linked list, so concatenation and alternatives need no extra arena. */
typedef regex_fragment_t fragment_t;
typedef struct {
    const uint8_t *pattern;
    size_t pos, len;
    uint8_t *code;
    size_t room;
    uint8_t states, ranges, features, groups;
} builder_t;

static const fragment_t empty = {RX_NONE, RX_NONE, RX_NONE, true};

static void put24(uint8_t *dst, rune32_t r)
{
    dst[0] = (uint8_t)r;
    dst[1] = (uint8_t)(r >> 8);
    dst[2] = (uint8_t)(r >> 16);
}

static uint8_t *link_at(builder_t *b, uint8_t pc)
{
    return &b->code[rx_instruction(pc) + 1];
}

static bool emit(builder_t *b, uint8_t op, rune32_t arg, fragment_t *out)
{
    if (b->states == REGEX_CONF_MAX_STATES || (size_t)rx_instruction(b->states) + RX_INST > b->room)
        return false;
    uint8_t pc = b->states++;
    uint8_t *ins = b->code + rx_instruction(pc);
    ins[0] = op;
    ins[1] = RX_NONE;
    put24(ins + 2, arg);
    *out = (fragment_t){pc, pc, pc, op != RX_LITERAL && op != RX_CLASS && op != RX_ANY};
    return true;
}

static void patch(builder_t *b, fragment_t f, uint8_t dest)
{
    uint8_t i = f.first;
    while (i != RX_NONE) {
        uint8_t *link = link_at(b, i);
        i = *link;
        *link = dest;
    }
}

static fragment_t concat(builder_t *b, fragment_t left, fragment_t right)
{
    if (left.start == RX_NONE) return right;
    patch(b, left, right.start);
    right.start = left.start;
    right.nullable = left.nullable && right.nullable;
    return right;
}

/* Finish the sequence on the left of '|' or at the end of a group. */
static regex_status_t reduce(builder_t *b, regex_frame_t *frame)
{
    fragment_t right = frame->sequence, left = frame->alternatives;
    if (right.start == RX_NONE && !emit(b, RX_JUMP, 0, &right))
        return REGEX_LIMIT;
    if (left.start == RX_NONE) {
        frame->alternatives = right;
    } else {
#if REGEX_CONF_ALTERNATION
        fragment_t split;
        if (!emit(b, RX_CHOICE, left.start, &split)) return REGEX_LIMIT;
        b->features |= RX_ALT;
        *link_at(b, split.start) = right.start;
        *link_at(b, left.last) = right.first;
        frame->alternatives = (fragment_t){split.start, left.first, right.last,
                                            left.nullable || right.nullable};
#else
        return REGEX_UNSUPPORTED;
#endif
    }
    frame->sequence = empty;
    return REGEX_OK;
}

static int peek(const builder_t *b)
{
    return b->pos < b->len ? b->pattern[b->pos] : -1;
}

static regex_status_t scalar(builder_t *b, rune32_t *r)
{
    utf8_feed_t d = {0};
    do {
        if (b->pos == b->len || utf8_feed_byte(&d, b->pattern[b->pos++]) == UTF8_RET_CORRUPT)
            return REGEX_INVALID_UTF8;
    } while (d.need);
    *r = d.value;
    return REGEX_OK;
}

static regex_status_t literal(builder_t *b, rune32_t *r)
{
    if (peek(b) != '\\') return scalar(b, r);
    if (++b->pos == b->len) return REGEX_SYNTAX;
    regex_status_t s = scalar(b, r);
    if (s != REGEX_OK) return s;
    if (rx_named(*r)) {
#if REGEX_CONF_NAMED
        *r += RX_PREDICATE;
        b->features |= RX_NAMED;
#else
        return REGEX_UNSUPPORTED;
#endif
    } else if (*r == 'r') *r = '\r';
    else if (*r == 'n') *r = '\n';
    else if (*r == 't') *r = '\t';
    else if ((*r >= '0' && *r <= '9') || (*r >= 'A' && *r <= 'Z') ||
             (*r >= 'a' && *r <= 'z'))
        return REGEX_UNSUPPORTED;
    return REGEX_OK;
}

#if REGEX_CONF_CLASSES
static regex_status_t add_range(builder_t *b, rune32_t lo, rune32_t hi)
{
    if (b->ranges == 255 || b->room < (size_t)rx_instruction(b->states) + RX_RANGE)
        return REGEX_LIMIT;
    b->room -= RX_RANGE;
    put24(b->code + b->room, lo);
    put24(b->code + b->room + 3, hi);
    ++b->ranges;
    return REGEX_OK;
}

static regex_status_t character_class(builder_t *b, fragment_t *out, rune32_t named)
{
    uint8_t first = b->ranges;
    bool negate = false;
    regex_status_t s;
    if (named) {
        s = add_range(b, named, named);
        if (s != REGEX_OK) return s;
    } else {
        ++b->pos; /* '[' */
        negate = peek(b) == '^';
        if (negate) ++b->pos;
        while (peek(b) != ']') {
            if (peek(b) < 0) return REGEX_SYNTAX;
            rune32_t lo, hi;
            s = literal(b, &lo);
            if (s != REGEX_OK) return s;
            hi = lo;
            if (peek(b) == '-' && b->pos + 1 < b->len && b->pattern[b->pos + 1] != ']') {
                ++b->pos;
                s = literal(b, &hi);
                if (s != REGEX_OK) return s;
                if (hi < lo || hi >= RX_PREDICATE) return REGEX_SYNTAX;
            }
            s = add_range(b, lo, hi);
            if (s != REGEX_OK) return s;
        }
        if (first == b->ranges) return REGEX_SYNTAX;
        ++b->pos;
    }
    b->features |= RX_CLASSES;
    rune32_t arg = first | ((rune32_t)(b->ranges - first) << 8) | ((rune32_t)negate << 16);
    return emit(b, RX_CLASS, arg, out) ? REGEX_OK : REGEX_LIMIT;
}
#endif

#if REGEX_CONF_BACKREF
/* Only previously closed capturing groups are legal. Consume the entire
 * decimal index so that an unavailable group never changes the pattern. */
static regex_status_t reference(builder_t *b, const regex_frame_t *first,
                                const regex_frame_t *frame, fragment_t *out)
{
    ++b->pos; /* backslash */
    unsigned group = 0;
    do {
        group = group * 10u + b->pattern[b->pos++] - '0';
        if (group > b->groups) return REGEX_SYNTAX;
    } while (peek(b) >= '0' && peek(b) <= '9');
    for (; frame != first; --frame)
        if (frame->group == group) return REGEX_SYNTAX;
    b->features |= RX_REF;
    /* A participating empty group is a successful zero-width reference. */
    return emit(b, RX_BACKREF, group, out) ? REGEX_OK : REGEX_LIMIT;
}
#endif

static regex_status_t atom(builder_t *b, fragment_t *out)
{
    int c = peek(b);
    if (c == '*' || c == '?' || c == '+') return REGEX_SYNTAX;
    if (c == '{' || c == '}') return REGEX_UNSUPPORTED;
    if (c == '[') {
#if REGEX_CONF_CLASSES
        return character_class(b, out, 0);
#else
        return REGEX_UNSUPPORTED;
#endif
    }
    if (c == '.' || c == '^' || c == '$') {
        ++b->pos;
        return emit(b, c == '.' ? RX_ANY : c == '^' ? RX_BEGIN : RX_END, 0, out)
            ? REGEX_OK : REGEX_LIMIT;
    }
    rune32_t r;
    regex_status_t s = literal(b, &r);
    if (s != REGEX_OK) return s;
#if REGEX_CONF_NAMED
    if (r >= RX_PREDICATE) return character_class(b, out, r);
#endif
    return emit(b, RX_LITERAL, r, out) ? REGEX_OK : REGEX_LIMIT;
}

#if REGEX_CONF_REPEAT
static regex_status_t repeat(builder_t *b, fragment_t *item, int c)
{
    fragment_t split;
    if (!emit(b, RX_LOOP, item->start, &split)) return REGEX_LIMIT;
    b->features |= RX_REPEAT;
    if (c == '?') {
        *link_at(b, item->last) = split.first;
        item->last = split.last;
    } else {
        patch(b, *item, split.start);
        item->first = item->last = split.first;
    }
    /* For a nullable body, use (body+)? so that the preferred empty
     * path can reach the exit before any lower-priority alternative.
     * Reusing the entry split here would prune it as already visited. */
    if (c == '*' && item->nullable) {
        if (!emit(b, RX_LOOP, item->start, &split)) return REGEX_LIMIT;
        *link_at(b, item->last) = split.first;
        item->last = split.last;
    }
    if (c != '+') {
        item->start = split.start;
        item->nullable = true;
    }
    ++b->pos;
    return REGEX_OK;
}
#endif

regex_status_t regex_compile(regex_compiler_t *compiler, regex_program_t *p,
                             uint8_t *storage, size_t capacity,
                             const void *pattern, size_t len, uint8_t flags)
{
    if (!compiler || !p || !storage || (!pattern && len)) return REGEX_INVALID_ARGUMENT;
    compiler->error_offset = 0;
    *p = (regex_program_t){0};
    if (flags & ~REGEX_CAPTURE) return REGEX_INVALID_ARGUMENT;
#if !REGEX_CONF_CAPTURES
    if (flags & REGEX_CAPTURE) return REGEX_UNSUPPORTED;
#endif
    builder_t b = { .pattern = pattern, .len = len, .code = storage, .room = capacity };
    regex_frame_t *frame = compiler->frames;
    *frame = (regex_frame_t){empty, empty, 0};

    for (;;) {
        int c = peek(&b);
        compiler->error_offset = b.pos;
        fragment_t item;
        regex_status_t s;
        if (c == '(') {
            if (frame == compiler->frames + REGEX_CONF_DEPTH) return REGEX_LIMIT;
            ++b.pos;
            uint8_t group = 0;
            if (peek(&b) == '?') {
                ++b.pos;
                if (peek(&b) != ':') return REGEX_UNSUPPORTED;
                ++b.pos;
            }
#if REGEX_CONF_CAPTURES
            else if (flags & REGEX_CAPTURE) {
                if (b.groups >= REGEX_CONF_CAPTURES) return REGEX_LIMIT;
                group = ++b.groups;
            }
#endif
            *++frame = (regex_frame_t){empty, empty, group};
            continue;
        }
        if (c < 0 || c == ')' || c == '|') {
            if (c == '|' && !REGEX_CONF_ALTERNATION) return REGEX_UNSUPPORTED;
            if ((c < 0 && frame != compiler->frames) ||
                (c == ')' && frame == compiler->frames)) return REGEX_SYNTAX;
            s = reduce(&b, frame);
            if (s != REGEX_OK) return s;
            if (c < 0) break;
            ++b.pos;
            if (c == '|') continue;
            item = frame->alternatives;
#if REGEX_CONF_CAPTURES
            if (frame->group) {
                fragment_t begin, end;
                if (!emit(&b, RX_TAG, 2 * frame->group, &begin) ||
                    !emit(&b, RX_TAG, 2 * frame->group + 1, &end)) return REGEX_LIMIT;
                b.features |= RX_SAVE;
                item = concat(&b, concat(&b, begin, item), end);
            }
#endif
            --frame;
#if REGEX_CONF_BACKREF
        } else if (c == '\\' && b.pos + 1 < b.len &&
                   b.pattern[b.pos + 1] >= '1' && b.pattern[b.pos + 1] <= '9') {
            if (!(flags & REGEX_CAPTURE)) return REGEX_UNSUPPORTED;
            s = reference(&b, compiler->frames, frame, &item);
            if (s != REGEX_OK) return s;
#endif
        } else {
            s = atom(&b, &item);
            if (s != REGEX_OK) return s;
        }
        int suffix = peek(&b);
        if (suffix == '?' || suffix == '*' || suffix == '+') {
            compiler->error_offset = b.pos;
            if (c == '^' || c == '$') return REGEX_SYNTAX;
#if REGEX_CONF_REPEAT
            s = repeat(&b, &item, suffix);
            if (s != REGEX_OK) return s;
#else
            return REGEX_UNSUPPORTED;
#endif
        }
        frame->sequence = concat(&b, frame->sequence, item);
    }

    fragment_t accept;
    if (!emit(&b, RX_ACCEPT, 0, &accept)) return REGEX_LIMIT;
    patch(&b, frame->alternatives, accept.start);
    uint16_t code_end = rx_instruction(b.states);
#if REGEX_CONF_CLASSES
    /* Ranges were written backwards. The order within a union is immaterial. */
    for (uint16_t at = RX_HEADER; at < code_end; at += RX_INST)
        if (storage[at] == RX_CLASS)
            storage[at + 2] = b.ranges - storage[at + 2] - storage[at + 3];
    memmove(storage + code_end, storage + b.room, RX_RANGE * b.ranges);
#endif
    uint8_t header[RX_HEADER] = {'R', 'X', 1, b.states, b.ranges,
                                  frame->alternatives.start, b.groups, b.features};
    memcpy(storage, header, RX_HEADER);
    return regex_open(p, storage, code_end + RX_RANGE * b.ranges);
}
#endif
