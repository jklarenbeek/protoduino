/* Protosim 08f. Isolate the byte exclusives used by the Pico SDK's
 * RP2350 spinlocks. Core 1 commits first. Core 0 must then lose even
 * with no scheduler, IPC, or polling timer in the test. */
#include <protoduino.h>
#include <sys/uart.h>

static volatile uint8_t bytes[3] = {0x5a, 0, 0xa5};
static volatile unsigned phase __attribute__((aligned(128)));
static volatile bool won;

static inline unsigned reserve_byte()
{
    unsigned v;
    __asm volatile ("ldaexb %0, [%1]" : "=&r"(v) : "r"(&bytes[1]) : "memory");
    return v;
}

static inline unsigned try_store(unsigned value)
{
    unsigned status;
    __asm volatile ("strexb %0, %1, [%2]" : "=&r"(status)
                    : "r"(value), "r"(&bytes[1]) : "memory");
    return status;
}

static void send_result(const char *text)
{
    while (*text) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8(*text++);
    }
}

void setup1()
{
    while (phase != 1) {}
    CC_MEMORY_BARRIER();
    unsigned old = reserve_byte();
    won = !old && !try_store(1);
    CC_MEMORY_BARRIER();
    phase = 2;
}

void setup()
{
    uart0_open(UART_BAUD_9600);
    unsigned old = reserve_byte();
    CC_MEMORY_BARRIER();
    phase = 1;
    while (phase != 2) {}
    CC_MEMORY_BARRIER();
    unsigned status = try_store(2);
    if (old || !won || bytes[0] != 0x5a || bytes[2] != 0xa5)
        send_result("FAIL control");
    else if (status != 1 || bytes[1] != 1)
        send_result("FAIL stale STREXB");
    else
        send_result("PASS");
    send_result("\n<DONE>");
}

void loop() {}
