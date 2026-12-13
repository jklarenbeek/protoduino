/* Drive real scheduler turns with a one-operation budget, a tiny input
 * ring, a busy event queue, a stalled output and a competing process. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <mod/regex.h>
#if REGEX_CONF_DFA
#include "temperature_dfa.h"
#else
#include "temperature.h"
#endif
#include "repeated.h"

PROCESS_INSTANCE(regex, filter);
PROCESS_INSTANCE(regex, other);
PROCESS(observer, "observer", 4);
static unsigned visits;
PROCESS_THREAD(observer, ev, data)
{
    (void)pt_process;
    (void)ev;
    (void)data;
    ++visits;
    return PT_WAITING;
}

static void check_ring(void)
{
    uint8_t bytes[17], input[64], output[64];
    for (unsigned i = 0; i < sizeof(input); ++i) input[i] = (uint8_t)(i + 1);
    for (size_t size = 2; size <= sizeof(bytes); ++size) {
        ipc_pipe_t ring;
        assert(ipc_pipe_init(&ring, bytes, size, NULL, NULL) == ERR_SUCCESS);
        for (size_t start = 0; start < size; ++start) {
            assert(ipc_pipe_write(&ring, input, size) == size - 1);
            assert(!ipc_pipe_write(&ring, input, 1));
            const uint8_t *view;
            size_t n = ipc_pipe_peek(&ring, &view);
            assert(n && !memcmp(view, input, n));
            assert(ipc_pipe_discard(&ring, size) == n);
            assert(ipc_pipe_read(&ring, output, size) == size - 1 - n);
            assert(!memcmp(output, input + n, size - 1 - n));
            assert(ipc_pipe_write(&ring, input, 1) == 1);
            assert(ipc_pipe_read(&ring, output, 1) == 1 && *output == *input);
            assert(ipc_pipe_write(&ring, input, 1) == 1);
            assert(ipc_pipe_discard(&ring, 1) == 1);
        }
    }
}

int main(void)
{
    check_ring();
    regex_program_t program;
    regex_t m, m2;
    REGEX_WORKSPACE(work, temperature_states);
    REGEX_WORKSPACE(work2, temperature_states);
    uint8_t tx[3], tx2[3];
    ipc_pipe_t out, out2;
    assert(regex_open_P(&program, temperature) == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
#if REGEX_CONF_BACKTRACK
    assert(regex_open_P(&program, repeated) == REGEX_OK);
#endif
    assert(regex_init(&m2, &program, work2, sizeof(work2), 0) == REGEX_OK);
    ipc_pipe_init(&out, tx, sizeof(tx), NULL, NULL);
    ipc_pipe_init(&out2, tx2, sizeof(tx2), NULL, NULL);
    process_init(NULL);
    assert(process_new(&process_type_regex, &filter));
    assert(process_new(&process_type_regex, &other));
    assert(process_new(&process_type_observer, &observer));
    filter.matcher = &m;
    other.matcher = &m2;
    assert(process_connect_pipe(&filter.base, &out));
    assert(process_connect_pipe(&other.base, &out2));
    for (unsigned i = 0; i < 3; ++i) process_run(); /* dispatch the three INITs */

#if REGEX_PIPE_CONF_CRLF
    /* A nine-byte payload fits even with CRLF. A lone CR counts as
     * payload, including the first CR of CRCRLF. */
    const char input[] = "T=1234°C\r\nT=0°C\n\r\nT=5°C\r\r\nT=0°C\rX\n"
                         "T=12345°C\r\nT=1234°C\rX\n\xf0\x9f\r\nT=-42°C\r\n";
#else
    const char input[] = "T=-42°C\nno\n\nT=0°C\n\xff" "bad\nT=12345678°C\nT=5°C\n";
#endif
#if REGEX_PIPE_CONF_FORWARD
#if REGEX_CONF_BACKTRACK && PROCESS_CONF_EVENT_INBOX
    filter.record = regex_record_buffer(&m);
    filter.capacity = 9;
#else
    uint8_t record[9];
    filter.record = record;
    filter.capacity = sizeof(record);
#endif
#if REGEX_PIPE_CONF_CRLF
    const char want[] = "T=1234°C\r\nT=0°C\nT=-42°C\r\n";
#else
    const char want[] = "T=-42°C\nT=0°C\nT=5°C\n";
#endif
#elif REGEX_PIPE_CONF_CRLF
    const char want[] = "11000!!!1";
#else
    const char want[] = "1001!11";
#endif
    char result[64] = {0};
    size_t sent = 0, got = 0;
#if REGEX_CONF_BACKTRACK
    /* Overflow the retained record, resynchronize, then compare UTF-8
     * captures as they wrap a three-byte pipe one byte at a time. */
    const char second[] = "12345678901234567\n温度:温度\n温度:湿度\n😀:😀\n";
#if REGEX_PIPE_CONF_MAX_BYTES == 9
    const char expected[] = "!!!1";
#else
    const char expected[] = "!101";
#endif
#else
    const char second[] = "X\n";
    const char expected[] = "0";
#endif
    size_t other_sent = 0, other_got = 0;
    /* Fill the global queue before the first poll (post must be retried). */
    while (process_post(NULL, EVENT_INTERVAL, NULL)) {}
    for (unsigned turn = 0; turn < 12000; ++turn) {
        if (turn == 2) assert(process_pause(&filter.base));
        if (turn == 25) assert(process_resume(&filter.base));
        if (turn % 7 == 0) process_post(NULL, EVENT_INTERVAL, NULL);
        sent += ipc_pipe_write(filter.base.pipein, (const uint8_t *)input + sent,
                               sizeof(input) - 1 - sent);
        if (other_sent < sizeof(second) - 1)
            other_sent += ipc_pipe_write(other.base.pipein, (const uint8_t *)second + other_sent, 1);
        process_run();
        uint8_t byte;
        if (ipc_pipe_read(&out2, &byte, 1)) {
            assert(other_got < sizeof(expected) - 1 && byte == expected[other_got]);
            ++other_got;
        }
        if (turn > 300 && turn % 11 == 0) {
            assert(got < sizeof(result) - 1);
            got += ipc_pipe_read(&out, (uint8_t *)result + got, 1);
        }
    }
    assert(visits > 100 && sent == sizeof(input) - 1);
    assert(got == sizeof(want) - 1 && !memcmp(result, want, got));
#if REGEX_PIPE_CONF_FORWARD
    assert(filter.dropped == (REGEX_PIPE_CONF_CRLF ? 3 : 2));
#endif
    assert(other_sent == sizeof(second) - 1 && other_got == sizeof(expected) - 1);
    for (unsigned i = 0; i < 50; ++i) process_run();
    assert(process_is_idle());
    puts("PASS regex pipe");
}
