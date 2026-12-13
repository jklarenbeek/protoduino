/* Time idle, polling and directed event turns, then prove scheduler progress.
 * With two cores, core 0 cancels an idle worker owned by core 1. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>

#if defined(CC_ARCH_RP2)
#include <stddef.h>
/* A byte that can be stored independently, within the original word. */
static_assert(offsetof(struct process, needs_poll) == offsetof(struct process, prio) + 2,
              "RP2 poll request must have its own byte");
static_assert(offsetof(struct process, thread) == offsetof(struct process, prio) + 4,
              "RP2 flags must fit before the thread pointer");
#endif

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

#elif defined(TEST_RAISE_TURNS)
/* No tick, logger, event or application poll. Check idleness before
 * every step so an extra call into the scheduler cannot hide a stall. */
PROCESS_DEFINE(fault, "fault", 2, uint8_t caught, cleaned;);
PROCESS_INSTANCE(fault, probe);

PROCESS_THREAD(fault, ev, data)
{
    (void)data;
    process_fault_t *self = PROCESS_SELF(fault);
    PROCESS_BEGIN();
    PROCESS_RAISE(42);
    PROCESS_CATCHANY()
    {
        if (ev == PROCESS_EVENT_POLL && PT_ERROR_STATE == 42) ++self->caught;
        PROCESS_RETHROW();
    }
    PROCESS_FINALLY()
    {
        if (ev == PROCESS_EVENT_EXIT) ++self->cleaned;
    }
    PROCESS_END();
}

void setup()
{
    process_init(NULL);
    uart0_open(UART_BAUD_9600);
    uint32_t total = 0, longest = 0;
    bool ok = true;
    for (unsigned round = 0; round < 64 && ok; ++round) {
        ok &= process_new(&process_type_fault, &probe) == &probe.base;
        for (unsigned step = 0; step < 3; ++step) {
            if (process_is_idle()) {
                ok = false;
                break;
            }
            uint32_t t = micros();
            process_run();
            uint32_t elapsed = micros() - t;
            total += elapsed;
            if (elapsed > longest) longest = elapsed;
            ok &= probe.caught == (step >= 1) && probe.cleaned == (step == 2);
        }
        ok &= probe.base.state == PROCESS_STATE_NONE && process_is_idle();
    }
    send_text("us 64 raises, max turn");
    number(total); number(longest);
    send_text(ok ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}

#elif defined(TEST_STARTUP_TURNS)
/* Compare the same number of successful registrations on older builds,
 * then exercise the case where INIT had no room in the shared ring. */
PROCESS_DEFINE(startup, "start", 2, uint8_t starts, early, polls;);
static process_startup_t batch[5];
PROCESS_THREAD(startup, ev, data)
{
    (void)data;
    process_startup_t *s = PROCESS_SELF(startup);
    if (ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
    if (ev == PROCESS_EVENT_INIT) ++s->starts;
    else if (!s->starts) ++s->early;
    if (ev == PROCESS_EVENT_POLL) ++s->polls;
    return PT_WAITING;
}

static bool start_batch(unsigned count, bool full)
{
    if (full) {
        while (process_post(NULL, EVENT_DATA_RECV, NULL)) {}
    }
    for (unsigned i = 0; i < count; ++i)
        if (!process_new(&process_type_startup, &batch[i])) return false;
    if (full) process_poll(&batch[0].base);
    return true;
}

void setup()
{
    process_init(NULL);
    uart0_open(UART_BAUD_9600);
    uint32_t total = 0, longest = 0;
    bool ok = true;
    for (unsigned round = 0; round < 64; ++round) {
        uint32_t t = micros();
        ok &= start_batch(3, false);
        uint32_t before = micros();
        process_run();
        uint32_t turn = micros() - before;
        if (turn > longest) longest = turn;
        for (unsigned i = 0; i < 3 && !process_is_idle(); ++i) process_run();
        total += micros() - t;
        for (unsigned i = 0; i < 3; ++i) {
            ok &= batch[i].starts == 1 && !batch[i].early;
            process_destroy(&batch[i].base);
        }
        process_run();
        ok &= process_is_idle();
    }
    send_text("us 64 batches of 3, max first turn");
    number(total); number(longest);
    ok &= start_batch(5, true);
    for (unsigned i = 0; i < PROCESS_CONF_EVENT_QUEUE_SIZE + 6; ++i) process_run();
    unsigned inits = 0, early = 0;
    for (unsigned i = 0; i < 5; ++i) {
        inits += batch[i].starts;
        early += batch[i].early;
    }
    send_text("\nfull ring starts, early calls");
    number(inits); number(early);
    ok &= inits == 5 && !early && batch[0].polls == 1 && process_is_idle();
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
