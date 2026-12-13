/* BUS_PINS=1 reads an SHT3x at 0x44 with external pull-ups.
 * BUS_PINS=2 uses native AVR or RP2 SPI with MOSI wired to MISO.
 * No pins are driven in the default build. See docs/i2c.md and docs/spi.md. */
#include <protoduino.h>
#include <sys/uart.h>
#include <sys/clock.h>
#ifndef BUS_PINS
#define BUS_PINS 0
#endif
#ifndef BUS_FIXTURE
#define BUS_FIXTURE 0
#endif
static bool done, ok = true;
static uint32_t longest;

static void send(const char *s)
{
  while (*s) {
    while (!uart0_tx_is_available()) {}
    uart0_tx_write8(*s++);
  }
}
static void number(int32_t value)
{
  if (value < 0) { send(" -"); value = -value; }
  else send(" ");
  char buf[12], *p = buf + sizeof(buf);
  *--p = 0;
  do { *--p = '0' + value % 10; value /= 10; } while (value);
  send(p);
}

#if BUS_PINS == 1
#include <lib/bus/i2c_soft.h>
#include <lib/bus/sht3x.h>
static i2c_soft_t lines;
static i2c_bus_t bus;
static sht3x_t sensor;
#if defined(CC_ARCH_RP2)
#include <hardware/gpio.h>
enum { CLOCK_PIN = 2, DATA_PIN = 3 };
static void drive(uint8_t pin, bool low) { gpio_set_dir(pin, low); }
static bool level(uint8_t pin) { return BUS_FIXTURE ? !gpio_get_dir(pin) : gpio_get(pin); }
static void prepare()
{
  gpio_init(CLOCK_PIN);
  gpio_init(DATA_PIN);
  gpio_put(CLOCK_PIN, 0);
  gpio_put(DATA_PIN, 0);
}
#else
#include <avr/io.h>
enum { CLOCK_PIN = 0, DATA_PIN = 1 };
static void drive(uint8_t pin, bool low)
{
  if (low) DDRB |= _BV(pin);
  else DDRB &= ~_BV(pin);
}
static bool level(uint8_t pin)
{
  return BUS_FIXTURE ? !(DDRB & _BV(pin)) : (PINB & _BV(pin)) != 0;
}
static void prepare()
{
  DDRB &= ~(_BV(CLOCK_PIN) | _BV(DATA_PIN));
  PORTB &= ~(_BV(CLOCK_PIN) | _BV(DATA_PIN));
}
#endif
#elif BUS_PINS == 2
#if defined(CC_ARCH_RP2)
#include <lib/bus/spi_rp2.h>
#include <hardware/gpio.h>
#include <hardware/clocks.h>
enum { SELECT_A = 1, SELECT_B = 5, CLOCK_PIN = 2, OUT_PIN = 3, IN_PIN = 4 };
static void select_device(uint8_t pin, bool active) { gpio_put(pin, !active); }
static spi_rp2_t controller;
#else
#include <lib/bus/spi_avr.h>
#if defined(__AVR_ATmega328P__)
enum { SELECT_A = 2, SELECT_B = 1, CLOCK_PIN = 5, OUT_PIN = 3, IN_PIN = 4 };
#elif defined(__AVR_ATmega2560__)
enum { SELECT_A = 0, SELECT_B = 4, CLOCK_PIN = 1, OUT_PIN = 2, IN_PIN = 3 };
#else
#error "Provide the controller pin map for this AVR"
#endif
static void select_device(uint8_t pin, bool active)
{
  if (active) PORTB &= ~_BV(pin);
  else PORTB |= _BV(pin);
}
static spi_avr_t controller = {select_device};
#endif
static spi_bus_t bus;
static spi_request_t request;
static spi_device_t device;
static uint8_t test, rx[2];
static const uint8_t sent[] = {0x96, 0x53};
static bool enqueue()
{
  device.mode = test & 3;
  device.cs = (test & 1) ? SELECT_B : SELECT_A;
  device.lsb_first = test & 4;
#if defined(CC_ARCH_RP2)
  device.hz = test == 0 ? 1 : 1000000UL / (1 + test);
#else
  device.hz = test == 0 ? 1 : F_CPU / (2UL << ((test - 1) % 7));
#endif
  request.device = &device;
  request.tx = sent;
  request.rx = rx;
  request.length = 2;
  request.timeout = 20000;
  return spi_submit(&bus, &request) == ERR_SUCCESS;
}
#elif BUS_PINS != 0
#error "Choose BUS_PINS=0, 1 or 2"
#endif

void setup()
{
  uart0_open(UART_BAUD_9600);
#if BUS_PINS == 1
  prepare();
  lines.low = drive;
  lines.read = level;
  lines.time_us = clock_time;
  lines.scl = CLOCK_PIN;
  lines.sda = DATA_PIN;
  lines.half_us = 5;
  bus.driver = i2c_soft_driver;
  bus.context = &lines;
#elif BUS_PINS == 2
#if defined(CC_ARCH_RP2)
  for (uint8_t pin = SELECT_A; pin <= SELECT_B; ++pin) {
    gpio_init(pin);
    if (pin == SELECT_A || pin == SELECT_B) {
      gpio_put(pin, true);
      gpio_set_dir(pin, true);
    } else gpio_set_function(pin, GPIO_FUNC_SPI);
  }
  controller.hw = spi0_hw;
  controller.peripheral_hz = clock_get_hz(clk_peri);
  controller.select = select_device;
  controller.internal_loopback = BUS_FIXTURE;
  bus.driver = spi_rp2_driver;
#else
  DDRB &= ~_BV(IN_PIN);
  PORTB |= _BV(SELECT_A) | _BV(SELECT_B);
  DDRB |= _BV(SELECT_A) | _BV(SELECT_B) | _BV(OUT_PIN) | _BV(CLOCK_PIN);
  bus.driver = spi_avr_driver;
#endif
  bus.context = &controller;
  ok = enqueue();
#endif
}

void loop()
{
  if (done) return;
  uint32_t start = micros();
#if BUS_PINS == 1
  if (start < 5000) return;
  if (!sensor.phase) ok &= sht3x_begin(&sensor, &bus, 0x44, 50000) == ERR_SUCCESS;
  i2c_step(&bus, start);
  uint8_t rc = sht3x_step(&sensor, start);
  done = rc != ERR_YIELDING;
  if (done) ok &= rc == (BUS_FIXTURE ? ERR_BUS_NACK : ERR_SUCCESS);
#elif BUS_PINS == 2
  spi_step(&bus, start);
  if (test == 1 && bus.polling && bus.phase == SPI_EXCHANGE) spi_cancel(&request);
  if (!request.bus) {
    ok &= request.status == (test == 0 ? ERR_ARG_INVALID : test == 1 ? ERR_PROC_CANCELLED : ERR_SUCCESS);
#if defined(CC_ARCH_RP2)
    if (test >= 2) {
      uint32_t divisor = spi0_hw->cpsr * ((spi0_hw->cr0 >> SPI_SSPCR0_SCR_LSB) + 1);
      ok &= gpio_get_out_level(SELECT_A) && gpio_get_out_level(SELECT_B);
      ok &= !!(spi0_hw->cr0 & SPI_SSPCR0_SPH_BITS) == !!(device.mode & 1);
      ok &= !!(spi0_hw->cr0 & SPI_SSPCR0_SPO_BITS) == !!(device.mode & 2);
      ok &= rx[0] == sent[0] && rx[1] == sent[1];
      ok &= (uint64_t)divisor * device.hz >= controller.peripheral_hz;
    }
#else
    ok &= (PORTB & (_BV(SELECT_A) | _BV(SELECT_B))) == (_BV(SELECT_A) | _BV(SELECT_B));
    if (test >= 2) {
      if (!BUS_FIXTURE) ok &= rx[0] == sent[0] && rx[1] == sent[1];
      uint8_t index = (test - 1) % 7;
      ok &= (SPCR & 3) == (index >> 1);
      ok &= !!(SPSR & _BV(SPI2X)) == (!(index & 1) && index != 6);
      ok &= ((SPCR >> CPHA) & 3) == device.mode;
      ok &= !!(SPCR & _BV(DORD)) == device.lsb_first;
    }
#endif
    done = !ok || ++test == 10;
    if (!done) ok = enqueue();
  }
#else
  done = true;
#endif
  uint32_t elapsed = micros() - start;
  if (elapsed > longest) longest = elapsed;
  if (!done) return;
#if BUS_PINS == 1
  if (ok && !BUS_FIXTURE) {
    send("cC cRH");
    number(sensor.temperature);
    number(sensor.humidity);
  }
#elif BUS_PINS == 2
  send("case status");
  number(test);
  number(request.status);
#endif
  send(" max us");
  number(longest);
  send(ok ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}
