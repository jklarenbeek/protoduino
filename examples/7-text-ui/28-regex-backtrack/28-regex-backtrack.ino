/* 28-regex-backtrack. Set -DREGEX_CONF_ENABLED=1 -DREGEX_CONF_BACKTRACK=1
 * for both sketch and library. Generate repeated.h in this directory with
 * tools/regexc --capture repeated '^([^:]+):\1$' > repeated.h
 */
#include <protoduino.h>
#include <sys/uart.h>
#include <lib/text/regex/regex.h>
#include "repeated.h"

#if !REGEX_CONF_BACKREF
#error "Enable the backtracking executor with at least one capture slot"
#endif

static regex_t m;
static REGEX_WORKSPACE(work, repeated_states);

static bool check(regex_program_t *p)
{
    if (regex_init(&m, p, work, sizeof(work), 0) != REGEX_OK) return false;
    const char same[] = "温度:温度";
    const char different[] = "温度:湿度";
    regex_span_t span;
    if (regex_match(&m, same, sizeof(same) - 1) != REGEX_MATCH ||
        !regex_span(&m, 1, &span) || span.begin != 0 || span.end != 6 ||
        regex_match(&m, different, sizeof(different) - 1) != REGEX_NO_MATCH)
        return false;
#if REGEX_CONF_STREAM
    /* One operation per call, even while comparing a backreference. */
    regex_reset(&m);
    size_t sent = 0;
    while (sent < sizeof(same) - 1) {
        size_t used;
        uint16_t budget = 1;
        regex_status_t s = regex_feed(&m, same + sent, 1, &used, &budget);
        if (s != REGEX_NEED_INPUT && s != REGEX_YIELD) return false;
        sent += used;
    }
    regex_status_t s;
    do {
        uint16_t budget = 1;
        s = regex_finish(&m, &budget);
    } while (s == REGEX_YIELD);
    if (s != REGEX_MATCH) return false;
#endif
    return true;
}

static bool run_checks(void)
{
    regex_program_t program;
    if (regex_open_P(&program, repeated) != REGEX_OK || !check(&program)) return false;
#if REGEX_CONF_COMPILE
    static regex_compiler_t compiler;
    static uint8_t bytes[sizeof(repeated)];
    const char pattern[] = "^([^:]+):\\1$";
    if (regex_compile(&compiler, &program, bytes, sizeof(bytes),
                      pattern, sizeof(pattern) - 1, REGEX_CAPTURE) != REGEX_OK ||
        !check(&program)) return false;
#endif
    return true;
}

void setup(void)
{
    uart0_open(UART_BAUD_9600);
    const char *s = run_checks() ? "PASS backtrack\n<DONE>\n" : "FAIL backtrack\n<DONE>\n";
    while (*s) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8((uint8_t)*s++);
    }
}

void loop(void) {}
