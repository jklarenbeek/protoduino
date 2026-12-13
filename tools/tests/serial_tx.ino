/* A single TX pipe write. No tick, RX interrupt or application poll can
 * rescue the device if it loses the wakeup from a draining UART. */
#include <protoduino.h>
#include <sys/process/serial.h>
#define PROCESS_CONF_SLEEP PROCESS_SLEEP_WAIT
#include <sys/idle.h>

#define SAMPLE "x\xc3\xa9\xe6\xb0\xb4\xf0\x9f\x8c\xb1\0\xff"
static const uint8_t payload[] = SAMPLE "abcd" SAMPLE "abcd" SAMPLE "abcd" SAMPLE "abcd" SAMPLE "DONE";
static_assert(sizeof(payload) - 1 == 80, "test requires an 80-byte burst");

PROCESS_DEFINE(observer, "event", 2, bool saw_backlog;);
PROCESS_INSTANCE(observer, target);

PROCESS_THREAD(observer, ev, data)
{
    (void)data;
    if (ev == EVENT_DATA_RECV)
        PROCESS_SELF(observer)->saw_backlog = ipc_pipe_available(&serial_process0_proc.tx_pipe) != 0;
    return PT_WAITING;
}

void setup()
{
#ifdef CC_ARCH_AVR
    idle_stop_core_clock();
#endif
    process_init(NULL);
    process_new(&process_type_serial_process0, &serial_process0_proc);
    serial_process0_proc.baud = UART_BAUD_9600;
    process_new(&process_type_observer, &target);
    process_run();

    ipc_pipe_t *pipe = &serial_process0_proc.tx_pipe;
    size_t start = 0;
#if TEST_SERIAL_PREFILL
    /* Start the wrapped pipe at a nonzero offset, then give the first
     * device poll a completely full UART ring. */
    if (ipc_pipe_write(pipe, payload, 77) != 77 || ipc_pipe_discard(pipe, 77) != 77)
        return;
    process_run();
#endif
    if (!process_post(&target.base, EVENT_DATA_RECV, NULL))
        return;
    CC_ATOMIC_RESTORE() {
#if TEST_SERIAL_PREFILL
        while (start < sizeof(payload) - 1 && serial0_write8(payload[start]))
            ++start;
#endif
        size_t left = sizeof(payload) - 1 - start;
        if (ipc_pipe_write(pipe, payload + start, left) != left)
            return;
#if TEST_SERIAL_PREFILL
        process_run();
        /* With the ring still full and IRQs masked the application event
         * has run, and the UART alone should own the next wakeup. */
        if (!process_is_idle())
            target.saw_backlog = false;
#endif
    }
#if !TEST_SERIAL_PREFILL
    process_run();
#endif
    /* The event must run on the first turn, before all bytes transfer. */
    if (!target.saw_backlog)
        ipc_pipe_write(pipe, (const uint8_t *)"!", 1);
}

void loop()
{
    process_run();
#ifdef CC_ARCH_AVR
    idle_run();
#else
    /* No SDK alarm either. A process poll sends a latched event. */
    if (process_is_idle()) __asm volatile ("wfe" ::: "memory");
#endif
}
