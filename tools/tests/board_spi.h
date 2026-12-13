/* Both drivers use the same external MOSI to MISO jumper. In each
 * pair the successor is already queued before its predecessor runs. */
#include <lib/bus/spi.h>
#if defined(CC_ARCH_RP2)
enum { SELECT_A = 1, SELECT_B = 5, CLK_PIN = 2, TX_PIN = 3, RX_PIN = 4 };
#elif defined(__AVR_ATmega328P__) || defined(BOARD_HOST)
enum { SELECT_A = 2, SELECT_B = 1, CLK_PIN = 5, TX_PIN = 3, RX_PIN = 4 };
#elif defined(__AVR_ATmega2560__)
enum { SELECT_A = 0, SELECT_B = 4, CLK_PIN = 1, TX_PIN = 2, RX_PIN = 3 };
#else
#error "Provide the SPI pin map for this board"
#endif

#if BOARD_BUS == 3 && BOARD_MODEL
static uint8_t outputs;
static void put(uint8_t pin, bool level)
{
  if (level) outputs |= 1u << pin;
  else outputs &= ~(1u << pin);
#ifdef BOARD_HOST
  trace_lines(outputs);
#endif
}
static bool get(uint8_t) { return outputs & (1u << TX_PIN); }
#elif defined(CC_ARCH_RP2)
static void put(uint8_t pin, bool level) { gpio_put(pin, level); }
static bool get(uint8_t pin) { return gpio_get(pin); }
#else
static void put(uint8_t pin, bool level)
{
  if (level) PORTB |= _BV(pin);
  else PORTB &= ~_BV(pin);
}
static bool get(uint8_t pin) { return PINB & _BV(pin); }
#endif

#if BOARD_BUS == 3
#include <lib/bus/spi_soft.h>
static spi_soft_t controller;
static const uint32_t base_hz = 5000;
#else
#ifndef BOARD_CANCEL_US
#define BOARD_CANCEL_US 24
#endif
static const uint32_t base_hz = 125000;
static void select_device(uint8_t pin, bool active) { put(pin, !active); }
#if defined(CC_ARCH_RP2)
#include <lib/bus/spi_rp2.h>
#include <hardware/clocks.h>
static spi_rp2_t controller;
#else
#include <lib/bus/spi_avr.h>
static spi_avr_t controller = {select_device};
#endif
#endif

static spi_bus_t bus;
static spi_request_t requests[2];
static spi_device_t devices[2];
static uint8_t replies[2][2], completed, first_rx;
static const uint8_t cancelled[] = {0xd6}, payload[] = {0x96, 0x53};

static void prepare()
{
#if BOARD_BUS == 3 && BOARD_MODEL
  put(SELECT_A, true);
  put(SELECT_B, true);
#elif defined(CC_ARCH_RP2)
  const uint8_t pins[] = { SELECT_A, SELECT_B, CLK_PIN, TX_PIN, RX_PIN };
  for (uint8_t pin : pins) {
    gpio_init(pin);
    bool cs = pin == SELECT_A || pin == SELECT_B;
    if (cs || BOARD_BUS == 3) {
      gpio_put(pin, cs);
      gpio_set_dir(pin, pin != RX_PIN);
    } else gpio_set_function(pin, GPIO_FUNC_SPI);
  }
#else
  DDRB &= ~_BV(RX_PIN);
  PORTB |= _BV(SELECT_A) | _BV(SELECT_B);
  DDRB |= _BV(SELECT_A) | _BV(SELECT_B) | _BV(CLK_PIN) | _BV(TX_PIN);
#endif
#if BOARD_BUS == 3
  controller.sck = CLK_PIN;
  controller.mosi = TX_PIN;
  controller.miso = RX_PIN;
  controller.write = put;
  controller.read = get;
  controller.time_us = clock_time;
  bus.driver = spi_soft_driver;
#elif defined(CC_ARCH_RP2)
  controller.hw = spi0_hw;
  controller.peripheral_hz = clock_get_hz(clk_peri);
  controller.select = select_device;
  controller.internal_loopback = BOARD_MODEL;
  bus.driver = spi_rp2_driver;
#else
  bus.driver = spi_avr_driver;
#endif
  bus.context = &controller;
}

/* Index zero is cancelled. The following eight exchanges rotate phase
 * and polarity so each select sees all four modes. */
static bool enqueue(uint8_t index)
{
  uint8_t which = index & 1, i = index ? index - 1 : 0;
  spi_request_t *r = requests + which;
  spi_device_t *dev = devices + which;
  if (r->bus) return false;
  dev->hz = base_hz << (i & 3);
  dev->cs = which ? SELECT_B : SELECT_A;
  dev->mode = (i + (i >> 2)) & 3;
  dev->lsb_first = i >= 4;
  r->device = dev;
  r->tx = index ? payload : cancelled;
  r->rx = replies[which];
  r->length = index ? 2 : 1;
  r->timeout = 30000;
  return spi_submit(&bus, r) == ERR_SUCCESS;
}

static uint8_t advance_probe(uint32_t now)
{
  static bool started, aborted;
#if BOARD_BUS == 2
  static bool issued;
  static uint32_t sent_at;
#endif
  if (!started) {
    if (!enqueue(0) || !enqueue(1)) return ERR_BUS_ERROR;
    started = true;
  }
  if (!aborted) {
#if BOARD_BUS == 2
    if (!issued) {
      spi_step(&bus, now);
      if (bus.head != requests) return ERR_BUS_ERROR;
      if (bus.phase == SPI_EXCHANGE && bus.polling) {
        sent_at = clock_time();
        issued = true;
      }
      return ERR_YIELDING;
    }
    // A logic trace must confirm the edge count on physical hardware.
    if (now - sent_at < BOARD_CANCEL_US) return ERR_YIELDING;
#else
    spi_step(&bus, now);
    if (bus.head != requests) return ERR_BUS_ERROR;
    if (controller.mask != 0x10 || !controller.leading) return ERR_YIELDING;
#endif
    spi_cancel(requests);
    if (requests[0].status != ERR_PROC_CANCELLED || bus.head != requests + 1)
      return ERR_BUS_ERROR;
    aborted = true;
    return enqueue(2) ? ERR_YIELDING : ERR_BUS_ERROR;
  }
  spi_request_t *r = bus.head;
  if (!r || r != requests + ((completed + 1) & 1)) return ERR_BUS_ERROR;
  spi_step(&bus, now);
  if (r->bus) return ERR_YIELDING;
  if (r->status != ERR_SUCCESS) return r->status;
  if (!completed) first_rx = r->rx[0];
#if BOARD_BUS == 3 || !BOARD_MODEL || defined(CC_ARCH_RP2)
  // simavr does not connect the physical jumper on the native port.
  if (r->rx[0] != payload[0] || r->rx[1] != payload[1]) return ERR_BUS_ERROR;
#endif
  if (++completed == 8) return bus.head ? ERR_BUS_ERROR : ERR_SUCCESS;
  if (completed < 7 && !enqueue(completed + 2)) return ERR_BUS_ERROR;
  return ERR_YIELDING;
}

static void release_probe()
{
  spi_cancel(requests);
  spi_cancel(requests + 1);
}
