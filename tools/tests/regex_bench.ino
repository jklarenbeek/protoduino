/* Simulator benchmark. The harness supplies temperature.h for the selected
 * engine and builds without search, captures or the on-device compiler. */
#define REGEX_PIPE_CONF_BUDGET 16
#include <protoduino.h>
#include <sys/uart.h>
#include <mod/regex.h>
#include "temperature.h"

static regex_t m;
#if REGEX_CONF_DFA
static const unsigned stream_bytes = sizeof(m);
#else
static REGEX_WORKSPACE(work, temperature_states);
static const unsigned stream_bytes = sizeof(m) + sizeof(work);
#endif
PROCESS_INSTANCE(regex, filter);
static ipc_pipe_t replies;
static uint8_t bytes[2];
static uint32_t elapsed, longest;
static unsigned turns;

static void send(const char *s)
{
    while (*s) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8(*s++);
    }
}

static void number(uint32_t n)
{
    char buf[12], *p = buf + sizeof(buf);
    *--p = 0;
    do {
        *--p = '0' + n % 10;
        n /= 10;
    } while (n);
    *--p = ' ';
    send(p);
}

/* Include both polling and any event delivered by the same scheduler turn. */
static bool record(const char *line, char want)
{
    size_t n = strlen(line);
    if (ipc_pipe_write(filter.base.pipein, (const uint8_t *)line, n) != n) return false;
    for (unsigned i = 0; i < 32; ++i) {
        uint32_t start = micros();
        process_run();
        uint32_t us = micros() - start;
        if (us > longest) longest = us;
        ++turns;
        uint8_t reply;
        if (ipc_pipe_read(&replies, &reply, 1))
            return reply == want && !ipc_pipe_available(filter.base.pipein);
    }
    return false;
}

static bool __attribute__((noinline)) measure()
{
    regex_program_t program;
    if (regex_open_P(&program, temperature) != REGEX_OK) return false;
#if REGEX_CONF_DFA
    if (regex_init(&m, &program, NULL, 0, 0) != REGEX_OK) return false;
#else
    if (regex_init(&m, &program, work, sizeof(work), 0) != REGEX_OK) return false;
#endif

    const char text[] = "T=-42°C";
    uint32_t start = micros();
    for (unsigned i = 0; i < 128; ++i) {
        __asm__ volatile ("" ::: "memory");
        if (regex_match(&m, text, sizeof(text) - 1) != REGEX_MATCH) return false;
    }
    elapsed = micros() - start;
    regex_reset(&m);
    process_init(NULL);
    process_new(&process_type_regex, &filter);
    filter.matcher = &m;
    ipc_pipe_init(&replies, bytes, sizeof(bytes), NULL, NULL);
    if (!process_connect_pipe(&filter.base, &replies)) return false;
    process_run();
    for (unsigned i = 0; i < 16; ++i) {
        if (!record("T=-42°C\n", '1') || !record("T=123456789°C\n", '1') ||
            !record("T=bad\n", '0') || !record("X😀\xff\n", '!')) return false;
    }
    return true;
}

/* Static storage only. Paint below the current frame and sample before
 * printing. Report the deepest changed byte, including interrupts. */
#ifdef __AVR__
extern "C" uint8_t __heap_start[];
#else
extern "C" uint8_t __StackTop[], __StackBottom[];
#endif

void setup()
{
    uart0_open(UART_BAUD_9600);
#ifdef __AVR__
    uintptr_t sp = SP, top = RAMEND + 1u, bottom = (uintptr_t)__heap_start;
#else
    uintptr_t sp, top = (uintptr_t)__StackTop, bottom = (uintptr_t)__StackBottom;
    __asm__ volatile ("mov %0, sp" : "=r"(sp));
#endif
    if (sp < bottom + 512 || sp > top) {
        send("FAIL stack space\n<DONE>");
        return;
    }
    uintptr_t at = sp - 512;
    for (uintptr_t i = at; i < sp; ++i) *(volatile uint8_t *)i = 0xa5;
    bool ok = measure();
    while (at < sp && *(volatile uint8_t *)at == 0xa5) ++at;
    ok = ok && at > sp - 512 && at < sp && elapsed && longest;
    send("program stream stack us128 max_turn_us turns64");
    number(sizeof(temperature));
    number(stream_bytes);
    number(top - at);
    number(elapsed);
    number(longest);
    number(turns);
    send(ok ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}

void loop() {}
