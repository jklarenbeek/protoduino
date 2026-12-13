#ifndef PROTODUINO_REGEX_DFA_TOOL_H
#define PROTODUINO_REGEX_DFA_TOOL_H

#include <lib/text/regex/regex.h>

/* Host only. Pass a validated RX1 program and space for max_bytes of RX2.
 * Returns a diagnostic on failure. No partial program is published. */
const char *regex_generate_dfa(const regex_program_t *p, uint8_t *output,
                               unsigned max_states, size_t max_bytes, size_t *size);

#endif
