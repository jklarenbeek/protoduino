/* serial:0 | regex | serial:0. Send LF-terminated records at 115200 baud.
 * T=-42°C returns 1. T=bad returns 0. Malformed UTF-8 returns !.
 * Build with -DREGEX_CONF_ENABLED=1 -DIPC_CONF_FAST_BYTE=1.
 * With -DPROCESS_CONF_CORES=2 the matcher runs on core 1.
 * Generate the local header using
 * tools/regexc temperature '^T=-?[0-9]+°C$' > temperature.h
 * For the fixed boolean matcher add -DREGEX_CONF_DFA=1 and generate
 * tools/regexc --dfa temperature '^T=-?[0-9]+°C$' > temperature_dfa.h
 */
#include <protoduino.h>
#include <sys/process/serial.h>
#include <sys/idle.h>
/* Amortize scheduler overhead at 115200 baud on the larger AVR. */
#ifndef REGEX_PIPE_CONF_BUDGET
#define REGEX_PIPE_CONF_BUDGET 512
#endif
#include <mod/regex.h>
#if REGEX_CONF_DFA
#include "temperature_dfa.h"
#else
#include "temperature.h"
#endif

static regex_t m;
static REGEX_WORKSPACE(work, temperature_states);
PROCESS_INSTANCE(regex, filter);
static bool connected;

static void start_filter(void)
{
    regex_program_t program;
    if (regex_open_P(&program, temperature) != REGEX_OK ||
        regex_init(&m, &program, work, sizeof(work), 0) != REGEX_OK) return;
    process_new(&process_type_regex, &filter);
    filter.matcher = &m;
#if REGEX_PIPE_CONF_FORWARD
#if REGEX_CONF_BACKTRACK
    filter.record = regex_record_buffer(&m);
    filter.capacity = REGEX_CONF_BACKTRACK_BYTES;
#else
    static uint8_t line[32];
    filter.record = line;
    filter.capacity = sizeof(line);
#endif
#endif
}

#if PROCESS_CONF_CORES > 1
static volatile bool ready;
void setup1(void)
{
    process_init(NULL);
    start_filter();
    CC_MEMORY_BARRIER();
    ready = true;
}

void loop1(void) { process_loop(); }
#endif

void setup(void)
{
    process_init(NULL);
    process_new(&process_type_serial_process0, &serial_process0_proc);
    serial_process0_proc.baud = 115200;
#if PROCESS_CONF_CORES == 1
    start_filter();
#endif
}

void loop(void)
{
    process_loop();
#if PROCESS_CONF_CORES > 1
    if (!ready) return;
    CC_MEMORY_BARRIER();
#endif
    if (!connected)
        connected = process_connect(&filter.base, &serial_process0_proc.base)
                 && process_connect(&serial_process0_proc.base, &filter.base);
}
