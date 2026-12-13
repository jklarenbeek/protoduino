/* Hold the owner between turns. An unrelated, blocked event keeps old
 * mail in the ring beyond cleanup and immediate reuse of a one-slot pool. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>

#if PROCESS_CONF_CORES != 2 || PROCESS_CONF_MAILBOX_SIZE < 9
#error "Run on two cores with at least eight usable mailbox slots"
#endif

PROCESS_DEFINE(probe, "probe", 2, unsigned init, polls, events, exits;);
PROCESS_POOL(probe, slot, 1);
PROCESS_INSTANCE(probe, other);
PROCESS_INSTANCE(probe, stop);
#if PROCESS_CONF_PIPELINES
static ipc_pipe_t stale, input;
static struct process device;
#endif

PROCESS_THREAD(probe, ev, data)
{
    (void)data;
    process_probe_t *p = PROCESS_SELF(probe);
    if (ev == PROCESS_EVENT_EXIT) {
        ++p->exits;
        return PT_FINALIZED;
    }
    if (ev == PROCESS_EVENT_INIT) ++p->init;
    if (ev == PROCESS_EVENT_POLL) ++p->polls;
    if (ev == EVENT_DATA_RECV) ++p->events;
    return PT_WAITING;
}

static volatile uint8_t ready, sent, reused, wrapped;
static volatile bool sender_ok;

static void signal(volatile uint8_t *flag)
{
    CC_MEMORY_BARRIER();
    *flag = 1;
    PROCESS_CONF_WAKE();
}

static void wait_for(volatile uint8_t *flag)
{
    while (!*flag) __asm volatile("wfe" ::: "memory");
    CC_MEMORY_BARRIER();
}

void setup1()
{
    process_init(NULL);
    wait_for(&ready);
    struct process *old = &slot[0].base;
    bool ok = process_post(&other.base, EVENT_DATA_RECV, NULL);
    ok &= process_post_from_isr(old, EVENT_DATA_RECV, NULL);
    process_poll(old);
    ok &= process_pause(old);
#if PROCESS_CONF_PIPELINES
    ok &= process_connect_pipe(old, &stale);
    device.type = PROCESS_TYPE_DEVICE;
    device.has_pipein = 1;
    device.pipein = &input;
    ok &= process_connect(&device, old);
#endif
    process_destroy(old);
    /* Force overflow, including a full wrap of the old loss counter. */
    unsigned fill = 0;
    while (process_post(&other.base, EVENT_DATA_RECV, NULL)) ++fill;
#if PROCESS_CONF_PIPELINES
    ok &= !process_connect(&device, &other.base);
#endif
    for (unsigned i = 0; i < 256; ++i) process_poll(&other.base);
    process_destroy(&stop.base);
    sender_ok = ok && fill;
    signal(&sent);

    /* A fresh send after the owner has published the replacement must
     * still work as head and tail cross the end of the mailbox. */
    wait_for(&reused);
    sender_ok = process_post(&slot[0].base, EVENT_DATA_RECV, NULL);
#if PROCESS_CONF_PIPELINES
    sender_ok &= process_connect(&device, &slot[0].base);
#endif
    signal(&wrapped);
}

void loop1() { __asm volatile("wfe" ::: "memory"); }

static void print_result(const char *text)
{
    while (*text) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8(*text++);
    }
}

void setup()
{
    process_init(NULL);
    uart0_open(UART_BAUD_9600);
    struct process *old = process_new(&process_type_probe, slot_alloc());
    process_run();
    process_new(&process_type_probe, &other);
    process_run();
    process_new(&process_type_probe, &stop);
    process_run();
    unsigned local = 0;
    while (process_post(&other.base, EVENT_DATA_RECV, NULL)) ++local;
    signal(&ready);
    wait_for(&sent);
    process_destroy(old);
    process_run(); /* release old while the first mail is still blocked */
    bool ok = sender_ok && slot_alloc() == &slot[0] && slot[0].exits == 1;
    if (ok) ok = process_new(&process_type_probe, slot_alloc()) == old;
    for (unsigned i = 0; i < local + PROCESS_CONF_MAILBOX_SIZE + 8; ++i) process_run();

    if (stop.exits != 1 || stop.base.state != PROCESS_STATE_NONE) {
        print_result("lost destroy\n");
        ok = false;
    }
    /* Old target got event, poll, pause, destroy and both pipe operations. */
    unsigned expected = local + PROCESS_CONF_MAILBOX_SIZE - 1 - (4 + 2 * !!PROCESS_CONF_PIPELINES);
    if (other.events != expected || other.polls != 1) {
        print_result("lost survivor mail or poll\n");
        ok = false;
    }
    if (slot[0].init != 1 || slot[0].events || slot[0].polls || slot[0].exits ||
        old->has_pipeout || old->state != PROCESS_STATE_CALLED) {
        print_result("stale mail\n");
        ok = false;
    }
#if PROCESS_CONF_PIPELINES
    ok &= !old->has_pipein && !input.wake_ctx && !input.wake_cb;
#endif
    ok &= process_is_idle();
    signal(&reused);
    wait_for(&wrapped);
    process_run();
    ok &= sender_ok && slot[0].events == 1 && process_is_idle();
#if PROCESS_CONF_PIPELINES
    ok &= old->has_pipein && old->pipein == &input &&
          input.wake_ctx == old && input.wake_cb == process_ipc_wake;
#endif
    print_result(ok ? "PASS mailbox overflow and reuse\n<DONE>" : "FAIL\n<DONE>");
}
void loop() {}
