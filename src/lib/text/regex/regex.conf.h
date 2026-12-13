#ifndef PROTODUINO_REGEX_CONF_H
#define PROTODUINO_REGEX_CONF_H

/* Set these for the entire build (library C files and sketch alike). */
#ifndef REGEX_CONF_ENABLED
#define REGEX_CONF_ENABLED 0
#endif

#if REGEX_CONF_ENABLED
/* Select exactly one executor for the entire build. */
#ifndef REGEX_CONF_DFA
#define REGEX_CONF_DFA 0
#endif
#if REGEX_CONF_DFA != 0 && REGEX_CONF_DFA != 1
#error "regex: DFA must be 0 or 1"
#endif
/* Omit sparse interval search if all generated maps fit the direct prefix. */
#ifndef REGEX_CONF_DFA_SPARSE
#define REGEX_CONF_DFA_SPARSE 1
#endif
#ifndef REGEX_CONF_BACKTRACK
#define REGEX_CONF_BACKTRACK 0
#endif
#if REGEX_CONF_BACKTRACK != 0 && REGEX_CONF_BACKTRACK != 1
#error "regex: BACKTRACK must be 0 or 1"
#endif
#ifndef REGEX_CONF_COMPILE
#if defined(__AVR__) || REGEX_CONF_DFA
#define REGEX_CONF_COMPILE 0
#else
#define REGEX_CONF_COMPILE 1
#endif
#endif
#ifndef REGEX_CONF_MAX_STATES
#ifdef __AVR__
#define REGEX_CONF_MAX_STATES 32
#else
#define REGEX_CONF_MAX_STATES 128
#endif
#endif
#ifndef REGEX_CONF_DEPTH
#define REGEX_CONF_DEPTH 8
#endif
#ifndef REGEX_CONF_CLASSES
#define REGEX_CONF_CLASSES 1
#endif
#ifndef REGEX_CONF_NAMED
#define REGEX_CONF_NAMED 0
#endif
#ifndef REGEX_CONF_IGNORECASE
#define REGEX_CONF_IGNORECASE 0
#endif
#ifndef REGEX_CONF_ALTERNATION
#define REGEX_CONF_ALTERNATION 1
#endif
#ifndef REGEX_CONF_REPEAT
#define REGEX_CONF_REPEAT 1
#endif
#ifndef REGEX_CONF_SEARCH
#define REGEX_CONF_SEARCH (!REGEX_CONF_DFA)
#endif
#ifndef REGEX_CONF_STREAM
#define REGEX_CONF_STREAM 1
#endif
#ifndef REGEX_CONF_CAPTURES
#define REGEX_CONF_CAPTURES REGEX_CONF_BACKTRACK
#endif
#ifndef REGEX_CONF_SPANS
#define REGEX_CONF_SPANS (REGEX_CONF_CAPTURES > 0)
#endif
#ifndef REGEX_CONF_BACKREF
#define REGEX_CONF_BACKREF (REGEX_CONF_BACKTRACK && REGEX_CONF_CAPTURES > 0)
#endif
#if REGEX_CONF_DFA && (REGEX_CONF_BACKTRACK || REGEX_CONF_COMPILE || REGEX_CONF_SEARCH || \
                       REGEX_CONF_IGNORECASE || REGEX_CONF_NAMED || REGEX_CONF_CAPTURES || \
                       REGEX_CONF_SPANS || REGEX_CONF_BACKREF)
#error "regex: DFA requires host-generated, case-sensitive boolean whole-record patterns"
#endif
#if REGEX_CONF_BACKREF && (!REGEX_CONF_BACKTRACK || !REGEX_CONF_CAPTURES)
#error "regex: BACKREF requires BACKTRACK and capture slots"
#endif

#if REGEX_CONF_BACKTRACK
/* The step ceiling is per record, independent of scheduler time slices. */
#ifndef REGEX_CONF_BACKTRACK_BYTES
#ifdef __AVR__
#define REGEX_CONF_BACKTRACK_BYTES 64
#else
#define REGEX_CONF_BACKTRACK_BYTES 512
#endif
#endif
#ifndef REGEX_CONF_BACKTRACK_FRAMES
#if !REGEX_CONF_ALTERNATION && !REGEX_CONF_REPEAT
#define REGEX_CONF_BACKTRACK_FRAMES 1
#elif defined(__AVR__)
#define REGEX_CONF_BACKTRACK_FRAMES 24
#else
#define REGEX_CONF_BACKTRACK_FRAMES 64
#endif
#endif
#ifndef REGEX_CONF_BACKTRACK_STEPS
#ifdef __AVR__
#define REGEX_CONF_BACKTRACK_STEPS 4096UL
#else
#define REGEX_CONF_BACKTRACK_STEPS 65536UL
#endif
#endif
#if REGEX_CONF_BACKTRACK_BYTES < 1 || REGEX_CONF_BACKTRACK_BYTES > 65534
#error "regex: BACKTRACK_BYTES must be 1..65534"
#endif
#if REGEX_CONF_BACKTRACK_FRAMES < 1 || REGEX_CONF_BACKTRACK_FRAMES > 65535
#error "regex: BACKTRACK_FRAMES must be 1..65535"
#endif
#if REGEX_CONF_BACKTRACK_STEPS < 1 || REGEX_CONF_BACKTRACK_STEPS > 0xffffffffUL
#error "regex: BACKTRACK_STEPS must be 1..4294967295"
#endif
#endif

#if REGEX_CONF_MAX_STATES < 1 || REGEX_CONF_MAX_STATES > 255
#error "regex: MAX_STATES must be 1..255"
#endif
#if REGEX_CONF_DEPTH < 1 || REGEX_CONF_DEPTH > 254
#error "regex: DEPTH must be 1..254"
#endif
#if REGEX_CONF_CAPTURES < 0 || REGEX_CONF_CAPTURES > 127 || (REGEX_CONF_CAPTURES && !REGEX_CONF_SPANS)
#error "regex: 0..127 capture groups, captures require spans"
#endif
#if REGEX_CONF_NAMED && !REGEX_CONF_CLASSES
#error "regex: named classes require classes"
#endif
#endif
#endif
