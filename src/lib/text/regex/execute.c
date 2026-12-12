#include "internal.h"
#if REGEX_CONF_ENABLED
#include <string.h>

/* A position is evaluated with one scalar of lookahead, or explicit EOF.
 * That keeps '$' independent of how a pipe split the input. */
enum { READ_BYTE, NEXT_PATH, VISIT, TEST_RANGE };

void regex_reset(regex_t *m)
{
    m->phase = READ_BYTE;
    m->count = m->produced = m->pending = 0;
    m->pos = m->end = 0;
    m->decoder.need = 0;
    m->found = m->final = false;
    m->status = REGEX_OK;
}

regex_status_t regex_init(regex_t *m, const regex_program_t *p,
                          regex_thread_t *workspace, size_t bytes, uint8_t flags)
{
    if (!m || !p || !workspace) return REGEX_INVALID_ARGUMENT;
    if (!p->size || !p->states) return REGEX_BAD_PROGRAM;
    if (bytes / sizeof(*workspace) < 2u * p->states) return REGEX_LIMIT;
    if (flags & ~((REGEX_CONF_SEARCH ? REGEX_SEARCH : 0) |
                  (REGEX_CONF_IGNORECASE ? REGEX_ICASE : 0)))
        return REGEX_UNSUPPORTED;
    m->program = *p;
    m->flags = flags;
    m->current = workspace;
    m->next = workspace + p->states;
    regex_reset(m);
    return REGEX_OK;
}

#if REGEX_CONF_SPANS
bool regex_span(const regex_t *m, uint8_t group, regex_span_t *out)
{
    if (!m || !out || m->status != REGEX_MATCH || group > m->program.groups)
        return false;
    regex_span_t span = m->result.span[group];
    if (span.begin == UINT32_MAX || span.end == UINT32_MAX) return false;
    *out = span;
    return true;
}
#endif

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

/* Seeds from the preceding scalar occupy the bottom of current. Deferred
 * branches grow down from its top. A seed comes from a consuming opcode
 * and a deferred path from a split, each at most once per position. Their
 * sum therefore fits in states slots. No recursion, even for empty loops. */
static bool next_path(regex_t *m)
{
    if (m->pending) {
        m->path = m->current[m->program.states - m->pending--];
    } else if (m->index < m->count) {
        m->path = m->current[m->index++];
    } else if (m->inject) {
        m->inject = false;
        m->path.pc = m->program.start;
#if REGEX_CONF_SPANS
        memset(m->path.span, 0xff, sizeof(m->path.span));
        m->path.span[0].begin = m->pos;
#endif
    } else {
        return false;
    }
    return true;
}

static void begin_position(regex_t *m)
{
    m->index = 0;
    m->inject = m->pos == 0;
#if REGEX_CONF_SEARCH
    if ((m->flags & REGEX_SEARCH) && !m->found) m->inject = true;
#endif
    memset(m->seen, 0, (m->program.states + 7u) / 8u);
    m->phase = NEXT_PATH;
}

static void consume(regex_t *m, bool hit)
{
    if (hit) m->next[m->produced++] = m->path;
    m->phase = NEXT_PATH;
}

static CC_ALWAYS_INLINE void visit(regex_t *m)
{
    const regex_program_t *p = &m->program;
    uint8_t pc = m->path.pc, mask = (uint8_t)(1u << (pc & 7));
    uint8_t *seen = &m->seen[pc >> 3];
    /* The first path to reach an instruction wins, including its tags. */
    if (*seen & mask) {
        m->phase = NEXT_PATH;
        return;
    }
    *seen |= mask;
    uint16_t at = rx_instruction(pc);
    uint8_t op = rx_read(p, at);
    m->path.pc = rx_read(p, at + 1);
    switch (op) {
    case RX_ACCEPT:
        if (m->final || (REGEX_CONF_SEARCH && (m->flags & REGEX_SEARCH))) {
            m->found = true;
#if REGEX_CONF_SPANS
            m->result = m->path;
            m->result.span[0].end = m->pos;
#endif
            /* Discard lower-priority alternatives. Higher-priority greedy
             * paths already in next can still supersede this match. */
            m->pending = 0;
            m->index = m->count;
            m->inject = false;
        }
        m->phase = NEXT_PATH;
        break;
    case RX_BEGIN:
        if (m->pos) m->phase = NEXT_PATH;
        break;
    case RX_END:
        if (!m->final) m->phase = NEXT_PATH;
        break;
    case RX_JUMP: break;
#if REGEX_CONF_ALTERNATION || REGEX_CONF_REPEAT
    case RX_CHOICE: case RX_LOOP:
        m->current[p->states - ++m->pending] = m->path;
        m->path.pc = rx_read(p, at + 2);
        break;
#endif
#if REGEX_CONF_CAPTURES
    case RX_TAG: {
        uint8_t slot = rx_read(p, at + 2);
        regex_span_t *span = &m->path.span[slot / 2];
        if (slot & 1) span->end = m->pos;
        else span->begin = m->pos;
        break;
    }
#endif
    case RX_LITERAL:
        consume(m, !m->final && equal(m, rx_value(p, at + 2)));
        break;
    case RX_ANY:
        consume(m, !m->final);
        break;
#if REGEX_CONF_CLASSES
    case RX_CLASS:
        m->range = rx_read(p, at + 2);
        m->remaining = rx_read(p, at + 3);
        m->negate = rx_read(p, at + 4);
        m->phase = m->final ? NEXT_PATH : TEST_RANGE;
        break;
#endif
    }
}

/* One unit reads one byte, visits one instruction (including selection) or
 * tests one range. Thread copies are bounded by REGEX_CONF_CAPTURES. */
static regex_status_t run(regex_t *m, const uint8_t *input, size_t len,
                          size_t *used, uint16_t *budget, bool finish)
{
    *used = 0;
    if (m->status != REGEX_OK) return (regex_status_t)m->status;
    if (!finish && m->final) return REGEX_INVALID_ARGUMENT;
    while (*budget) {
        if (m->phase == READ_BYTE && *used == len && !finish)
            return REGEX_NEED_INPUT;
        --*budget;
        switch (m->phase) {
        case READ_BYTE:
            if (finish) {
                if (m->decoder.need) return REGEX_INVALID_UTF8;
                m->final = true;
            } else {
                if (m->end == UINT32_MAX - 1) return REGEX_LIMIT;
                ++m->end;
                int8_t rc = utf8_feed_byte(&m->decoder, input[(*used)++]);
                if (rc == UTF8_RET_CORRUPT) return REGEX_INVALID_UTF8;
                if (rc == UTF8_RET_INCOMPLETE) break;
            }
            begin_position(m);
            break;
        case NEXT_PATH:
            if (!next_path(m)) {
                if (m->final) return m->found ? REGEX_MATCH : REGEX_NO_MATCH;
                regex_thread_t *tmp = m->current;
                m->current = m->next;
                m->next = tmp;
                m->count = m->produced;
                m->produced = 0;
                m->pos = m->end;
                m->phase = READ_BYTE;
                break;
            }
            m->phase = VISIT;
            /* fall through */
        case VISIT:
            visit(m);
            break;
#if REGEX_CONF_CLASSES
        case TEST_RANGE: {
            bool hit = in_range(m, rx_range(&m->program, m->range++));
            if (hit || !--m->remaining) consume(m, hit != m->negate);
            break;
        }
#endif
        }
    }
    return REGEX_YIELD;
}

#if REGEX_CONF_STREAM
regex_status_t regex_feed(regex_t *m, const void *input, size_t len,
                          size_t *used, uint16_t *budget)
{
    if (!m || (!input && len) || !used || !budget) return REGEX_INVALID_ARGUMENT;
    regex_status_t s = run(m, input, len, used, budget, false);
    if (s != REGEX_YIELD && s != REGEX_NEED_INPUT) m->status = s;
    return s;
}

regex_status_t regex_finish(regex_t *m, uint16_t *budget)
{
    size_t unused;
    if (!m || !budget) return REGEX_INVALID_ARGUMENT;
    regex_status_t s = run(m, NULL, 0, &unused, budget, true);
    if (s != REGEX_YIELD) m->status = s;
    return s;
}
#endif

regex_status_t regex_match(regex_t *m, const void *input, size_t len)
{
    if (!m || (!input && len)) return REGEX_INVALID_ARGUMENT;
    regex_reset(m);
    const uint8_t *bytes = input;
    regex_status_t s;
    do {
        uint16_t budget = UINT16_MAX;
        size_t used;
        s = run(m, bytes, len, &used, &budget, len == 0);
        if (used) bytes += used;
        len -= used;
    } while (s == REGEX_YIELD || s == REGEX_NEED_INPUT);
    m->status = s;
    return s;
}
#endif
