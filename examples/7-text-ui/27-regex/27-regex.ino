/* 27-regex. Build with -DREGEX_CONF_ENABLED=1 for all translation units.
 * Regenerate the flash program with
 *   tools/regexc temperature '^T=-?[0-9]+°C$' > temperature.h
 * The same fixture also exercises a RAM program when the compiler is on.
 */
#include <protoduino.h>
#include <sys/uart.h>
#include <lib/text/regex/regex.h>
#include "temperature.h"

static regex_t m;
static REGEX_WORKSPACE(work, temperature_states);
static regex_program_t program;

static bool check_program(void)
{
    if (regex_init(&m, &program, work, sizeof(work), 0) != REGEX_OK) return false;
    const char text[] = "T=-42°C";
    if (regex_match(&m, text, sizeof(text) - 1) != REGEX_MATCH ||
        regex_match(&m, "T=°C", sizeof("T=°C") - 1) != REGEX_NO_MATCH ||
        regex_match(&m, "\xf0\x9f", 2) != REGEX_INVALID_UTF8) return false;
#if REGEX_CONF_STREAM
    regex_reset(&m);
    size_t i = 0;
    while (i < sizeof(text) - 1) {
        size_t used;
        uint16_t budget = 1;
        regex_status_t s = regex_feed(&m, text + i, 1, &used, &budget);
        if (s != REGEX_NEED_INPUT && s != REGEX_YIELD) return false;
        i += used;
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

static bool check(void)
{
    if (regex_open_P(&program, temperature) != REGEX_OK || !check_program()) return false;
#if REGEX_CONF_COMPILE
    static regex_compiler_t compiler;
    static uint8_t bytes[sizeof(temperature)];
    const char pattern[] = "^T=-?[0-9]+°C$";
    if (regex_compile(&compiler, &program, bytes, sizeof(bytes),
                      pattern, sizeof(pattern) - 1, 0) != REGEX_OK || !check_program())
        return false;
#if REGEX_CONF_CAPTURES && REGEX_CONF_SEARCH && REGEX_CONF_IGNORECASE
    const char capture[] = "(é+)";
    regex_span_t span;
    if (regex_compile(&compiler, &program, bytes, sizeof(bytes),
                      capture, sizeof(capture) - 1, REGEX_CAPTURE) != REGEX_OK ||
        regex_init(&m, &program, work, sizeof(work), REGEX_SEARCH | REGEX_ICASE) != REGEX_OK ||
        regex_match(&m, "😀Éé!", sizeof("😀Éé!") - 1) != REGEX_MATCH ||
        !regex_span(&m, 1, &span) || span.begin != 4 || span.end != 8)
        return false;
#endif
#endif
    return true;
}

void setup(void)
{
    uart0_open(UART_BAUD_9600);
    const char *s = check() ? "PASS regex\n<DONE>\n" : "FAIL regex\n<DONE>\n";
    while (*s) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8((uint8_t)*s++);
    }
}

void loop(void) {}
