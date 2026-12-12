/* Time idle, polling and directed event turns, then prove scheduler progress.
 * With two cores, core 0 cancels an idle worker owned by core 1. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>

static void send_text(const char *s)
{
    while (*s) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8((uint8_t)*s++);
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
    send_text(" ");
    send_text(p);
}

#if defined(TEST_PIPE_TURNS)
#include <string.h>
#include <sys/ipc.h>

/* Keep this measurement separate from the scheduler's flash and RAM. */
static ipc_pipe_t pipe_data;
static uint8_t ring[13], output[7];
static const uint8_t input[] = "ab\xc3\xa9\xe6\xb0\xb4";

static bool transfer(size_t len)
{
    unsigned total = 0;
    uint32_t t = micros();
    for (unsigned i = 0; i < 512; ++i) {
        total += ipc_pipe_write(&pipe_data, input, len);
        total += ipc_pipe_read(&pipe_data, output, len);
        __asm__ volatile ("" ::: "memory");
    }
    number(micros() - t);
    return total == 1024 * len && !memcmp(input, output, len);
}

void setup()
{
    uart0_open(UART_BAUD_9600);
    if (ipc_pipe_init(&pipe_data, ring, sizeof(ring), NULL, NULL) != ERR_SUCCESS ||
        pipe_data.buf != ring || pipe_data.size != sizeof(ring) ||
        pipe_data.head || pipe_data.tail) {
        send_text("FAIL pipe init\n<DONE>");
        return;
    }
    send_text("us pipe 1B 7B");
    bool ok = transfer(1);
    ok &= transfer(7);
    send_text(ok ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}

#else
PROCESS_DEFINE(worker, "worker", 2, volatile uint8_t steps;);
PROCESS_INSTANCE(worker, task);

PROCESS_THREAD(worker, ev, data)
{
    (void)data;
    process_worker_t *w = PROCESS_SELF(worker);
    PROCESS_BEGIN();
    for (;;) PROCESS_WAIT_EVENT();

    PT_FINALLY(&pt_process->pt)
    if (ev == PROCESS_EVENT_EXIT) ++w->steps;
    PROCESS_WAIT_EVENT();
    if (ev == PROCESS_EVENT_EXIT) ++w->steps;
    PROCESS_END();
}

#if PROCESS_CONF_CORES == 2

static volatile uint8_t ready, finished;

void setup1()
{
    process_init(NULL);
    process_new(&process_type_worker, &task);
    process_run();
    CC_MEMORY_BARRIER();
    ready = 1;
    PROCESS_CONF_WAKE();
}

void loop1()
{
    process_run();
    if (!finished && task.base.state == PROCESS_STATE_NONE) {
        CC_MEMORY_BARRIER();
        finished = 1;
        PROCESS_CONF_WAKE();
    }
    if (process_is_idle()) __asm volatile("wfe" ::: "memory");
}

void setup()
{
    process_init(NULL);
    uart0_open(UART_BAUD_9600);
    while (!ready) __asm volatile("wfe" ::: "memory");
    CC_MEMORY_BARRIER();
    process_destroy(&task.base);
    while (!finished) __asm volatile("wfe" ::: "memory");
    CC_MEMORY_BARRIER();
    send_text(task.steps == 2 ? "PASS remote cleanup\n<DONE>" : "FAIL remote cleanup\n<DONE>");
}

#else

PROCESS_DEFINE(counter, "counter", 2, unsigned polls, events; bool repeat;);
PROCESS_INSTANCE(counter, meter);

PROCESS_THREAD(counter, ev, data)
{
    (void)data;
    process_counter_t *c = PROCESS_SELF(counter);
    if (ev == PROCESS_EVENT_POLL) {
        ++c->polls;
        if (c->repeat) process_poll(pt_process);
    }
    if (ev == EVENT_DATA_RECV) ++c->events;
    return PT_WAITING;
}

void setup()
{
    const unsigned rounds = 512;
    process_init(NULL);
    uart0_open(UART_BAUD_9600);
    process_new(&process_type_counter, &meter);
    process_run();

    uint32_t t = micros();
    for (unsigned i = 0; i < rounds; ++i) process_run();
    uint32_t idle = micros() - t;
    t = micros();
    for (unsigned i = 0; i < rounds; ++i) {
        process_poll(&meter.base);
        process_run();
    }
    uint32_t polls = micros() - t;
    t = micros();
    for (unsigned i = 0; i < rounds; ++i) {
        process_post(&meter.base, EVENT_DATA_RECV, NULL);
        process_run();
    }
    uint32_t events = micros() - t;
    bool ok = meter.events == rounds && meter.polls == rounds;

    process_new(&process_type_worker, &task);
    process_run();
    process_destroy(&task.base);
    process_run();
    process_run();
    ok &= task.steps == 2 && task.base.state == PROCESS_STATE_NONE;

    meter.repeat = true;
    process_poll(&meter.base);
    process_post(&meter.base, EVENT_DATA_RECV, NULL);
    unsigned turns = 0;
    while (meter.events == rounds && turns < 32) {
        process_run();
        ++turns;
    }
    meter.repeat = false;
    send_text("us idle poll event");
    number(idle); number(polls); number(events);
    send_text("\ncleanup steps"); number(task.steps);
    send_text("\nevents delivered"); number(meter.events - rounds);
    send_text(" in turns"); number(turns);
    ok &= meter.events == rounds + 1 && turns == 1;
    send_text(ok ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}
#endif
#endif

void loop() {}
