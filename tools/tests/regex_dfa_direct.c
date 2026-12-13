/* No streaming, parser, NFA interpreter or sparse search. */
#include <assert.h>
#include <stdio.h>
#include <lib/text/regex/regex.h>
#include "temperature_dfa.h"

int main(void)
{
    regex_program_t program;
#if REGEX_CONF_MAX_STATES < 8
    assert(regex_open_P(&program, temperature) == REGEX_LIMIT);
#else
    /* One state and column, one boundary at U+0100. */
    const uint8_t sparse[] = {'R','X',2,1,1,0,1,0, 0, 0,1,0,0, 1};
    assert(regex_open(&program, sparse, sizeof(sparse)) == REGEX_UNSUPPORTED);
    assert(regex_open_P(&program, temperature) == REGEX_OK);
    regex_t m;
    assert(regex_init(&m, &program, NULL, 0, 0) == REGEX_OK);
    assert(regex_match(&m, "T=-42°C", sizeof("T=-42°C") - 1) == REGEX_MATCH);
    assert(regex_match(&m, "😀", 4) == REGEX_NO_MATCH);
    assert(regex_match(&m, "😀\xff", 5) == REGEX_INVALID_UTF8);
    assert(regex_match(&m, NULL, 0) == REGEX_NO_MATCH);
#endif
    puts("PASS DFA direct-only configuration");
}
