#include "internal.h"
#if REGEX_CONF_ENABLED && REGEX_CONF_BACKTRACK
#include "match.h"
#include <string.h>

/* The input is validated in full before the first path runs. No pointer
 * into a borrowed input chunk survives a yield. A branch saves its own
 * offsets and empty-loop history, including the values of all captures. */
enum { COLLECT, START, VISIT, RETRY, TEST_RANGE, COMPARE_REF };

void regex_reset(regex_t *m)
{
    m->phase = COLLECT;
    m->status = REGEX_OK;
    m->decoder.need = 0;
    m->depth = m->length = m->start = 0;
    m->steps_left = REGEX_CONF_BACKTRACK_STEPS;
}

regex_status_t regex_init(regex_t *m, const regex_program_t *p,
                          regex_thread_t *workspace, size_t bytes, uint8_t flags)
{
    return rx_prepare(m, p, workspace, bytes, flags);
}

#if REGEX_CONF_SPANS
bool regex_span(const regex_t *m, uint8_t group, regex_span_t *out)
{
    if (!m || !out || m->status != REGEX_MATCH || group > m->program.groups)
        return false;
#if REGEX_CONF_CAPTURES
    if (group) {
        uint16_t begin = m->path.group[group - 1].begin;
        uint16_t end = m->path.group[group - 1].end;
        if (begin > end || end > m->path.pos) return false;
        *out = (regex_span_t){begin, end};
        return true;
    }
#endif
    *out = (regex_span_t){m->start, m->path.pos};
    return true;
}
#endif

/* Called only at a scalar boundary before the end of validated UTF-8.
 * One scalar is at most four bytes, regardless of record or pattern size. */
static rune32_t next_scalar(const uint8_t *input, uint16_t *pos)
{
    utf8_feed_t decoder = {0};
    do {
        utf8_feed_byte(&decoder, input[(*pos)++]);
    } while (decoder.need);
    return decoder.value;
}

static void progressed(regex_t *m)
{
#if REGEX_CONF_REPEAT
    memset(m->path.seen, 0, sizeof(m->path.seen));
#endif
    m->phase = VISIT;
}

static regex_status_t visit(regex_t *m, const uint8_t *input)
{
    const regex_program_t *p = &m->program;
    regex_thread_t *path = &m->path;
    uint8_t pc = path->pc;
    uint16_t at = rx_instruction(pc);
    uint8_t op = rx_read(p, at);
    path->pc = rx_read(p, at + 1);
#if REGEX_CONF_REPEAT
    /* Suppress zero-width cycles on this path only. Other alternatives at
     * the same byte may carry different captures and must remain eligible. */
    uint8_t mask = (uint8_t)(1u << (pc & 7));
    if (path->seen[pc >> 3] & mask) {
#if REGEX_CONF_BACKREF
        /* With references, a final empty iteration can change the text
         * compared downstream. Take the loop exit with the updated tags.
         * The saved alternative still restores the preceding capture. */
        if (rx_read(p, 7) & RX_REF) {
            if (op == RX_LOOP) return REGEX_OK;
        } else
#endif
        {
            m->phase = RETRY;
            return REGEX_OK;
        }
    }
    path->seen[pc >> 3] |= mask;
#endif
    switch (op) {
    case RX_ACCEPT:
        if (path->pos == m->length || (REGEX_CONF_SEARCH && (m->flags & REGEX_SEARCH)))
            return REGEX_MATCH;
        m->phase = RETRY;
        break;
    case RX_BEGIN:
        if (path->pos) m->phase = RETRY;
        break;
    case RX_END:
        if (path->pos != m->length) m->phase = RETRY;
        break;
    case RX_JUMP: break;
#if REGEX_CONF_ALTERNATION || REGEX_CONF_REPEAT
    case RX_CHOICE: case RX_LOOP:
        if (m->depth == m->capacity) return REGEX_LIMIT;
        m->stack[m->depth++] = *path;
        path->pc = rx_read(p, at + 2);
        break;
#endif
#if REGEX_CONF_CAPTURES
    case RX_TAG: {
        uint8_t slot = rx_read(p, at + 2), group = slot / 2 - 1;
        if (slot & 1) {
            path->group[group].end = path->pos;
        } else {
            path->group[group].begin = path->pos;
            path->group[group].end = UINT16_MAX;
        }
        break;
    }
#endif
#if REGEX_CONF_BACKREF
    case RX_BACKREF: {
        uint8_t group = rx_read(p, at + 2) - 1;
        m->ref = path->group[group].begin;
        m->ref_end = path->group[group].end;
        if (m->ref > m->ref_end || m->ref_end > path->pos)
            m->phase = RETRY; /* unmatched or still open */
        else if (m->ref < m->ref_end)
            m->phase = COMPARE_REF;
        break;
    }
#endif
#if REGEX_CONF_CLASSES
    case RX_CLASS:
#endif
    case RX_LITERAL: case RX_ANY:
        if (path->pos == m->length) {
            m->phase = RETRY;
            break;
        }
        m->decoder.value = next_scalar(input, &path->pos);
#if REGEX_CONF_CLASSES
        if (op == RX_CLASS) {
            m->range = rx_read(p, at + 2);
            m->remaining = rx_read(p, at + 3);
            m->negate = rx_read(p, at + 4);
            m->phase = TEST_RANGE;
            break;
        }
#endif
        if (op == RX_ANY || equal(m, rx_value(p, at + 2))) progressed(m);
        else m->phase = RETRY;
        break;
    default: return REGEX_BAD_PROGRAM;
    }
    return REGEX_OK;
}

#if REGEX_CONF_BACKREF
/* Charge every compared byte, or every scalar pair with simple case
 * mapping. A suspended byte comparison may be mid-scalar. The interpreter
 * resumes instruction dispatch only on success at a scalar boundary. */
static void compare_ref(regex_t *m, const uint8_t *input)
{
    if (m->path.pos == m->length) {
        m->phase = RETRY;
        return;
    }
    bool same;
#if REGEX_CONF_IGNORECASE
    if (m->flags & REGEX_ICASE) {
        m->decoder.value = next_scalar(input, &m->path.pos);
        same = equal(m, next_scalar(input, &m->ref));
    } else
#endif
    {
        same = input[m->path.pos++] == input[m->ref++];
    }
    if (!same) m->phase = RETRY;
    else if (m->ref == m->ref_end) progressed(m);
}
#endif

/* Each step is also charged against the persistent per-record ceiling.
 * This includes scans for another start, failed paths and class probes. */
static regex_status_t run(regex_t *m, const uint8_t *input, uint16_t *budget)
{
    if (!*budget) return REGEX_YIELD;
    if (m->phase == COLLECT) {
        if (m->decoder.need) return REGEX_INVALID_UTF8;
        m->phase = START;
    }
    while (*budget) {
        if (!m->steps_left) return REGEX_LIMIT;
        --m->steps_left;
        --*budget;
        switch (m->phase) {
        case START:
            m->path.pc = m->program.start;
            m->path.pos = m->start;
#if REGEX_CONF_CAPTURES
            memset(m->path.group, 0xff, sizeof(m->path.group));
#endif
            progressed(m);
            break;
        case VISIT: {
            regex_status_t s = visit(m, input);
            if (s != REGEX_OK) return s;
            break;
        }
        case RETRY:
            if (m->depth) {
                m->path = m->stack[--m->depth];
                m->phase = VISIT;
            }
#if REGEX_CONF_SEARCH
            else if ((m->flags & REGEX_SEARCH) && m->start < m->length) {
                next_scalar(input, &m->start);
                m->phase = START;
            }
#endif
            else return REGEX_NO_MATCH;
            break;
#if REGEX_CONF_CLASSES
        case TEST_RANGE: {
            bool hit = in_range(m, rx_range(&m->program, m->range++));
            if (hit || !--m->remaining) {
                if (hit != m->negate) progressed(m);
                else m->phase = RETRY;
            }
            break;
        }
#endif
#if REGEX_CONF_BACKREF
        case COMPARE_REF:
            compare_ref(m, input);
            break;
#endif
        default: return REGEX_BAD_PROGRAM;
        }
    }
    return REGEX_YIELD;
}

#if REGEX_CONF_STREAM
regex_status_t regex_feed(regex_t *m, const void *input, size_t len,
                          size_t *used, uint16_t *budget)
{
    if (!m || (!input && len) || !used || !budget) return REGEX_INVALID_ARGUMENT;
    *used = 0;
    if (m->status != REGEX_OK) return (regex_status_t)m->status;
    if (m->phase != COLLECT) return REGEX_INVALID_ARGUMENT;
    const uint8_t *bytes = input;
    while (*budget) {
        if (*used == len) return REGEX_NEED_INPUT;
        if (!m->steps_left || m->length == REGEX_CONF_BACKTRACK_BYTES)
            return m->status = REGEX_LIMIT;
        --*budget;
        --m->steps_left;
        uint8_t b = bytes[(*used)++];
        m->record[m->length++] = b;
        if (utf8_feed_byte(&m->decoder, b) == UTF8_RET_CORRUPT)
            return m->status = REGEX_INVALID_UTF8;
    }
    return REGEX_YIELD;
}

regex_status_t regex_finish(regex_t *m, uint16_t *budget)
{
    if (!m || !budget) return REGEX_INVALID_ARGUMENT;
    if (m->status != REGEX_OK) return (regex_status_t)m->status;
    regex_status_t s = run(m, m->record, budget);
    if (s != REGEX_YIELD) m->status = s;
    return s;
}
#endif

regex_status_t regex_match(regex_t *m, const void *input, size_t len)
{
    if (!m || (!input && len)) return REGEX_INVALID_ARGUMENT;
    regex_reset(m);
    const uint8_t *bytes = input;
    /* A synchronous caller already owns a stable record. Borrow it. */
    while (m->length < len) {
        if (!m->steps_left || m->length == REGEX_CONF_BACKTRACK_BYTES)
            return m->status = REGEX_LIMIT;
        --m->steps_left;
        if (utf8_feed_byte(&m->decoder, bytes[m->length++]) == UTF8_RET_CORRUPT)
            return m->status = REGEX_INVALID_UTF8;
    }
    regex_status_t s;
    do {
        uint16_t budget = UINT16_MAX;
        s = run(m, bytes, &budget);
    } while (s == REGEX_YIELD);
    m->status = s;
    return s;
}
#endif
