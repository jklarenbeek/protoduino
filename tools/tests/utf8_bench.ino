/* Time the same RAM spans on both cores. No UART output inside timed loops. */
#include <protoduino.h>
#include <sys/uart.h>
#include <lib/text/utf8.h>

#define FOUR(x) x x x x
static char ascii[] = FOUR("0123456789abcdef");
static char mixed[] = FOUR("abé水😀12345");
static_assert(sizeof(ascii) == 65 && sizeof(mixed) == 65, "64-byte samples");

static void send_text(const char *s)
{
    while (*s) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8((uint8_t)*s++);
    }
}

static void elapsed(uint32_t us)
{
    char buf[12], *p = buf + sizeof(buf);
    *--p = 0;
    do {
        *--p = '0' + us % 10;
        us /= 10;
    } while (us);
    send_text(" ");
    send_text(p);
}

static bool measure(char *s, unsigned count)
{
    const unsigned rounds = 128;
    unsigned sum = 0;
    uint32_t start = micros();
    for (unsigned i = 0; i < rounds; ++i) {
        __asm__ volatile ("" : : : "memory");  // Keep the scans inside the loop under LTO.
        sum += utf8_strlen32(s);
    }
    elapsed(micros() - start);
    if (sum != rounds * count) return false;

    sum = 0;
    start = micros();
    for (unsigned i = 0; i < rounds; ++i) {
        __asm__ volatile ("" : : : "memory");
        sum += utf8_validn(s, 64);
    }
    elapsed(micros() - start);
    return sum == rounds;
}

void setup(void)
{
    uart0_open(UART_BAUD_9600);
    send_text("us length validn\nascii");
    bool ok = measure(ascii, 64);
    send_text("\nmixed");
    ok &= measure(mixed, 40);
    send_text(ok ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}

void loop(void) {}
