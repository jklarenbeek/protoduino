/* Sweep a one-shot timer interrupt through a directed event, including
 * both changes of the packed scheduler state around the callback. No
 * tick or second interrupt can rescue a lost poll. ATmega328P/2560. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>
#include <avr/interrupt.h>

PROCESS_DEFINE(receiver, "receiver", 2, unsigned polls, events;);
PROCESS_INSTANCE(receiver, target);

PROCESS_THREAD(receiver, ev, data)
{
    (void)data;
    process_receiver_t *r = PROCESS_SELF(receiver);
    if (ev == PROCESS_EVENT_POLL) ++r->polls;
    if (ev == EVENT_DATA_RECV) ++r->events;
    return PT_WAITING;
}

ISR(TIMER1_COMPA_vect)
{
    TIMSK1 = 0;
    process_poll(&target.base);
}

static bool check(unsigned delay_cycles)
{
    target.polls = target.events = 0;
    if (!process_post(&target.base, EVENT_DATA_RECV, NULL)) return false;
    TCNT1 = 0;
    OCR1A = delay_cycles;
    TIFR1 = _BV(OCF1A);
    TIMSK1 = _BV(OCIE1A);
    TCCR1B = _BV(CS10);
    process_run();
    while (TIMSK1 && TCNT1 < 2000) {}
    TCCR1B = 0;
    process_run();
    return !TIMSK1 && target.polls == 1 && target.events == 1 && process_is_idle();
}

void setup()
{
    process_init(NULL);
    process_new(&process_type_receiver, &target);
    process_run();
    TIMSK0 = 0; // keep the core's timer interrupt out of this phase sweep
    TCCR1A = TCCR1B = 0;
    unsigned missed = 0;
    for (unsigned i = 1; i <= 512; ++i) if (!check(i)) ++missed;
    uart0_open(UART_BAUD_9600);
    char failure[] = "FAIL 000 poll phases\n<DONE>";
    for (int i = 7, n = missed; i >= 5; --i, n /= 10) failure[i] = '0' + n % 10;
    const char *s = missed ? failure : "PASS 512 poll phases\n<DONE>";
    while (*s) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8(*s++);
    }
}

void loop() {}
