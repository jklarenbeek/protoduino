/* Two clients on one software SPI bus. The default loopback needs no
 * wiring. UART0 prints "SPI ✓" once at 9600 baud, or '?' on failure.
 * Set SPI_EXAMPLE_GPIO to 1 to use the pins below and connect MOSI to MISO. */
#define TICK_CONF_MILLIS 1
#include <protoduino.h>
#include <sys/tick.h>
#include <sys/uart.h>
#include <mod/spi.h>
#include <lib/bus/spi_soft.h>

#ifndef SPI_EXAMPLE_GPIO
#define SPI_EXAMPLE_GPIO 0
#endif

#if SPI_EXAMPLE_GPIO && defined(CC_ARCH_RP2)
#include <hardware/gpio.h>
enum { CS_A = 2, CS_B, SCK_PIN, MOSI_PIN, MISO_PIN };  // GP2 through GP6
static void set_pin(uint8_t pin, bool level) { gpio_put(pin, level); }
static bool get_pin(uint8_t pin) { return gpio_get(pin); }
static void setup_pins()
{
  for (uint8_t pin = CS_A; pin <= MISO_PIN; ++pin) {
    gpio_init(pin);
    gpio_put(pin, pin == CS_A || pin == CS_B);
    gpio_set_dir(pin, pin != MISO_PIN);
  }
}
#elif SPI_EXAMPLE_GPIO
#include <avr/io.h>
enum { CS_A = 0, CS_B, SCK_PIN, MOSI_PIN, MISO_PIN };  // PB0 through PB4
static void set_pin(uint8_t pin, bool level)
{
  if (level) PORTB |= _BV(pin);
  else PORTB &= ~_BV(pin);
}
static bool get_pin(uint8_t pin) { return (PINB & _BV(pin)) != 0; }
static void setup_pins()
{
  DDRB &= ~_BV(MISO_PIN);
  PORTB |= _BV(CS_A) | _BV(CS_B);
  DDRB |= _BV(CS_A) | _BV(CS_B) | _BV(SCK_PIN) | _BV(MOSI_PIN);
}
#else
enum { CS_A = 0, CS_B, SCK_PIN, MOSI_PIN, MISO_PIN };
static bool mosi;
static void set_pin(uint8_t pin, bool level) { if (pin == MOSI_PIN) mosi = level; }
static bool get_pin(uint8_t) { return mosi; }
static void setup_pins() {}
#endif

PROCESS_INSTANCE(spi, worker);
static spi_soft_t pins;
static const spi_device_t first = {1000, CS_A, 0, false};
static const spi_device_t second = {2000, CS_B, 3, true};
static spi_request_t a, b;
static const uint8_t prefix[] = {'S', 'P', 'I', ' '};
static uint8_t reply[] = {0, 0, 0, 0, 0xe2, 0x9c, 0x93, '\n'};
static uint8_t sent;
static bool queued;

void setup()
{
  process_init(NULL);
  uart0_open(UART_BAUD_9600);
  setup_pins();
  pins.sck = SCK_PIN;
  pins.mosi = MOSI_PIN;
  pins.miso = MISO_PIN;
  pins.write = set_pin;
  pins.read = get_pin;
  pins.time_us = clock_time;
  process_new(&process_type_spi, &worker);
  worker.bus.driver = spi_soft_driver;
  worker.bus.context = &pins;

  a.device = &first;
  a.tx = prefix;
  a.rx = reply;
  a.length = sizeof(prefix);
  b.device = &second;
  b.tx = b.rx = reply + sizeof(prefix);  // exchange the suffix in place
  b.length = sizeof(reply) - sizeof(prefix);
  a.timeout = b.timeout = 150000;         // microseconds per client
  queued = spi_submit(&worker.bus, &a) == ERR_SUCCESS &&
           spi_submit(&worker.bus, &b) == ERR_SUCCESS;
  tick_start();
}

void loop()
{
  process_run();
  tick_run();
  if (a.status == ERR_YIELDING || b.status == ERR_YIELDING ||
      sent == sizeof(reply) || !uart0_tx_is_available()) return;
  if (!queued || a.status || b.status) {
    uart0_tx_write8('?');
    sent = sizeof(reply);
  } else {
    uart0_tx_write8(reply[sent++]);
  }
}
