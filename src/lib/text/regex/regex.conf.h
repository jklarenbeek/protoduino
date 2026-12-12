#ifndef PROTODUINO_REGEX_CONF_H
#define PROTODUINO_REGEX_CONF_H

/* Set these for the entire build (library C files and sketch alike). */
#ifndef REGEX_CONF_ENABLED
#define REGEX_CONF_ENABLED 0
#endif

#if REGEX_CONF_ENABLED
#ifndef REGEX_CONF_COMPILE
#ifdef __AVR__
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
#define REGEX_CONF_SEARCH 1
#endif
#ifndef REGEX_CONF_STREAM
#define REGEX_CONF_STREAM 1
#endif
#ifndef REGEX_CONF_CAPTURES
#define REGEX_CONF_CAPTURES 0
#endif
#ifndef REGEX_CONF_SPANS
#define REGEX_CONF_SPANS (REGEX_CONF_CAPTURES > 0)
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
