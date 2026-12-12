/* Exercise native scans at each alignment, including embedded NUL. */
#include <protoduino.h>
#include <sys/uart.h>
#include <lib/text/utf8.h>
#include <string.h>

static bool check()
{
    char buf[40];
    for (uint8_t i = 0; i < 4; ++i) {
        char *p = buf + i;
        memset(p, 'a', 36);
        p[7] = 0;
        for (uint8_t n = 0; n <= 32; ++n) {
            if (utf8_ascii_prefix(p, n) != n || !utf8_validn(p, n)) return false;
            memcpy(p + n, "\xf0\x90\x80\x80", 4);
            for (uint8_t k = 1; k <= 4; ++k)
                if (utf8_ascii_prefix(p, n + k) != n ||
                    utf8_validn(p, n + k) != (k == 4)) return false;
            memset(p + n, 'a', 4);
            p[7] = 0;
        }
    }
    return utf8_valid("�") && !utf8_valid("\xed\xa0\x80") &&
        utf8_strlen("ab😀é水") == 5 && utf8_strlen32("x\xf0\x80") == 3 &&
        utf8_strlen("") == 0 && utf8_strlen32("\xc0\x80!") == 2;
}

void setup()
{
    uart0_open(UART_BAUD_9600);
    const char *s = check() ? "PASS\n<DONE>" : "FAIL\n<DONE>";
    while (*s) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8((uint8_t)*s++);
    }
}

void loop() {}
