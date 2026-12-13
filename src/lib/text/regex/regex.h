#ifndef PROTODUINO_REGEX_H
#define PROTODUINO_REGEX_H

#include <protoduino-config.h>
#if REGEX_CONF_ENABLED
#include "../utf8_feed.h"
#include <stddef.h>

typedef enum {
    REGEX_OK, REGEX_NEED_INPUT, REGEX_YIELD, REGEX_MATCH, REGEX_NO_MATCH,
    REGEX_INVALID_UTF8, REGEX_LIMIT, REGEX_SYNTAX, REGEX_UNSUPPORTED,
    REGEX_BAD_PROGRAM, REGEX_INVALID_ARGUMENT
} regex_status_t;

/* Compile flags and execution flags are separate. */
#define REGEX_CAPTURE 1u
#define REGEX_SEARCH  1u
#define REGEX_ICASE   2u

/* A view of immutable bytecode. The backing array outlives all matchers. */
typedef struct {
    const uint8_t *bytes;
#if defined(__AVR__) && defined(RAMPZ)
    uint_farptr_t flash;
#endif
    uint16_t size;
#if REGEX_CONF_DFA
#if REGEX_CONF_DFA_SPARSE
    uint16_t boundaries;
#endif
    uint8_t states, columns, prefix, in_flash;
#else
    uint8_t states, start, groups, in_flash;
#endif
} regex_program_t;

CC_EXTERN regex_status_t regex_open(regex_program_t *p, const uint8_t *bytes, size_t size);
#if defined(__AVR__) && defined(RAMPZ)
CC_EXTERN regex_status_t regex_open_far(regex_program_t *p, uint_farptr_t flash, size_t size);
#define regex_open_P(p, array) regex_open_far((p), pgm_get_far_address(array), sizeof(array))
#elif defined(__AVR__)
CC_EXTERN regex_status_t regex_open_near(regex_program_t *p, const uint8_t *flash, size_t size);
#define regex_open_P(p, array) regex_open_near((p), (array), sizeof(array))
#else
#define regex_open_P(p, array) regex_open((p), (array), sizeof(array))
#endif

#if REGEX_CONF_COMPILE
/* The compiler stack is reusable as soon as regex_compile returns. */
typedef struct { uint8_t start, first, last; bool nullable; } regex_fragment_t;
typedef struct {
    regex_fragment_t alternatives, sequence;
    uint8_t group;
} regex_frame_t;
typedef struct {
    regex_frame_t frames[REGEX_CONF_DEPTH + 1];
    size_t error_offset;
} regex_compiler_t;

CC_EXTERN regex_status_t regex_compile(regex_compiler_t *compiler, regex_program_t *program,
                                        uint8_t *storage, size_t capacity,
                                        const void *pattern, size_t len, uint8_t flags);
#endif

typedef struct { uint32_t begin, end; } regex_span_t;
#if REGEX_CONF_DFA
/* There is no thread list. New callers can pass NULL, 0 to regex_init.
 * The macro keeps sketches that switch executors source-compatible. */
typedef uint8_t regex_thread_t;
#define REGEX_WORKSPACE(name, states) regex_thread_t *const name = NULL

typedef struct {
    regex_program_t program;
    utf8_feed_t decoder;
    uint32_t length;
#if REGEX_CONF_DFA_SPARSE
    uint16_t lo, hi;
#else
    uint8_t hi;
#endif
    uint8_t state, status;
} regex_t;
#elif REGEX_CONF_BACKTRACK
/* A rollback snapshot. Use 16-bit offsets inside bounded records and
 * reserve UINT16_MAX for groups which have not participated. */
typedef struct {
    uint16_t pos;
    uint8_t pc;
#if REGEX_CONF_REPEAT
    uint8_t seen[(REGEX_CONF_MAX_STATES + 7) / 8];
#endif
#if REGEX_CONF_CAPTURES
    struct { uint16_t begin, end; } group[REGEX_CONF_CAPTURES];
#endif
} regex_thread_t;

/* Alternatives depend on the input as well as the program size. */
#define REGEX_WORKSPACE(name, states) regex_thread_t name[REGEX_CONF_BACKTRACK_FRAMES]

typedef struct {
    regex_program_t program;
    regex_thread_t *stack, path;
    utf8_feed_t decoder;
    uint32_t steps_left;
    uint16_t depth, capacity, length, start;
    uint8_t flags, phase, status;
#if REGEX_CONF_CLASSES
    uint8_t range, remaining;
    bool negate;
#endif
#if REGEX_CONF_BACKREF
    uint16_t ref, ref_end;
#endif
#if REGEX_CONF_STREAM
    uint8_t record[REGEX_CONF_BACKTRACK_BYTES];
#endif
} regex_t;
#else
typedef struct {
    uint8_t pc;
#if REGEX_CONF_SPANS
    regex_span_t span[1 + REGEX_CONF_CAPTURES];
#endif
} regex_thread_t;

#define REGEX_WORKSPACE(name, states) regex_thread_t name[2u * (states)]

/* All mutable state belongs to one stream. Fields are private. */
typedef struct {
    regex_program_t program;
    regex_thread_t *current, *next;
    regex_thread_t path;
#if REGEX_CONF_SPANS
    regex_thread_t result;
#endif
    utf8_feed_t decoder;
    uint32_t pos, end;
    uint8_t seen[(REGEX_CONF_MAX_STATES + 7) / 8];
    uint8_t flags, phase, count, index, pending, produced;
    uint8_t status;
    bool inject, found, final;
#if REGEX_CONF_CLASSES
    uint8_t range, remaining;
    bool negate;
#endif
} regex_t;
#endif

/* Pass sizeof(workspace) in bytes. Use flags 0 for a full-record match. */
CC_EXTERN regex_status_t regex_init(regex_t *m, const regex_program_t *p,
                                    regex_thread_t *workspace, size_t bytes, uint8_t flags);
CC_EXTERN void regex_reset(regex_t *m);
CC_EXTERN regex_status_t regex_match(regex_t *m, const void *input, size_t len);

#if REGEX_CONF_STREAM
#if REGEX_CONF_BACKTRACK
/* The pipe adapter may use the same storage for forwarding. The bytes
 * remain valid until the next feed, including across regex_reset(). */
static inline uint8_t *regex_record_buffer(regex_t *m) { return m->record; }
#endif
/* Subtracts work from *budget. Discard precisely *used bytes, even on
 * YIELD. Resume with the unread suffix. Finish explicitly at record end,
 * repeating finish on YIELD. Results are final only after finish. */
CC_EXTERN regex_status_t regex_feed(regex_t *m, const void *input, size_t len,
                                    size_t *used, uint16_t *budget);
CC_EXTERN regex_status_t regex_finish(regex_t *m, uint16_t *budget);
#endif
#if REGEX_CONF_SPANS
/* Half-open UTF-8 byte offsets. Group zero is the entire match. */
CC_EXTERN bool regex_span(const regex_t *m, uint8_t group, regex_span_t *out);
#endif
#endif
#endif
