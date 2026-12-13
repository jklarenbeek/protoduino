/* Library orders 03a/03c. No pins by default. Choose ONE harness:
 * 1 = open-drain register reads, 2 = native SPI, 3 = software SPI.
 * BOARD_MODEL=1 is a simulator control. Never use it as board evidence. */
#ifndef BOARD_BUS
#define BOARD_BUS 0
#endif
#ifndef BOARD_MODEL
#define BOARD_MODEL 0
#endif

#if BOARD_BUS == 0
void setup() {}
void loop() {}
#else
#ifndef BOARD_HOST
#include <protoduino.h>
#include <sys/uart.h>
#include <sys/clock.h>
#if defined(CC_ARCH_RP2)
#include <hardware/gpio.h>
#endif
#endif

#if BOARD_BUS == 1
#include "board_i2c.h"
#elif BOARD_BUS == 2 || BOARD_BUS == 3
#include "board_spi.h"
#else
#error "Choose BOARD_BUS=0, 1, 2 or 3"
#endif

static uint32_t initialized, longest;
static bool done;
static void emit(const char *s)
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
  do { *--p = '0' + n % 10; n /= 10; } while (n);
  *--p = ' ';
  emit(p);
}

void setup()
{
  uart0_open(UART_BAUD_9600);
  prepare();
  initialized = clock_time();
}

void loop()
{
  if (done) return;
  uint32_t start = clock_time();
  // Give the pins time to settle before the first transaction.
  if (start - initialized < 5000) return;
  uint8_t result = advance_probe(start);
  uint32_t elapsed = clock_time() - start;
  if (elapsed > longest) longest = elapsed;
  if (result == ERR_YIELDING && start - initialized < 500000) return;
  done = true;
  release_probe();
  emit(BOARD_MODEL ? "MODEL " : "PINS ");
#if defined(BOARD_HOST)
  emit("host");
#elif defined(__AVR_ATmega328P__)
  emit("atmega328p");
#elif defined(__AVR_ATmega2560__)
  emit("atmega2560");
#elif PICO_RP2350
  emit("rp2350");
#elif PICO_RP2040
  emit("rp2040");
#else
#error "Choose a tested board pin map"
#endif
#if BOARD_BUS == 1
  emit(" I2C");
  number(recovered);
  for (uint8_t i = 0; i < 4; ++i) number(reply[i]);
#else
  emit(BOARD_BUS == 2 ? " SPI" : " GPIO");
  number(completed);
  number(first_rx);
#endif
  number(longest);
  emit(result == ERR_SUCCESS ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}
#endif
