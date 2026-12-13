/* The second pin pair is an open-drain register peripheral. Only the
 * wires connect it to the controller. It observes edges, never driver state.
 * With BOARD_EXTERNAL the second pair only injects the two stuck lines. */
#ifndef BOARD_EXTERNAL
#define BOARD_EXTERNAL 0
#endif
#ifndef BOARD_ADDRESS
#define BOARD_ADDRESS 0x48
#endif
#ifndef BOARD_REGISTER
#define BOARD_REGISTER 3
#endif
#if BOARD_ADDRESS < 8 || BOARD_ADDRESS > 0x77 || BOARD_REGISTER < 0 || BOARD_REGISTER > 254
#error "Choose a seven-bit device address and two consecutive registers"
#endif
#if BOARD_EXTERNAL && BOARD_MODEL
#error "An external peripheral requires physical pins"
#endif
#define I2C_SOFT_CONF_CLEAR 1
#include <lib/bus/i2c_soft.h>

#if defined(CC_ARCH_RP2)
enum { SCL_PIN = 2, SDA_PIN, PEER_SCL, PEER_SDA };
#else
enum { SCL_PIN = 0, SDA_PIN, PEER_SCL, PEER_SDA };
#endif

#if BOARD_MODEL
static uint8_t pulled;
static void drive(uint8_t pin, bool down)
{
  if (down) pulled |= 1u << pin;
  else pulled &= ~(1u << pin);
#ifdef BOARD_HOST
  trace_lines(!(pulled & 5), !(pulled & 10));
#endif
}
static bool high(uint8_t pin)
{
  return !(pulled & ((pin == SCL_PIN || pin == PEER_SCL) ?
          (1u << SCL_PIN) | (1u << PEER_SCL) : (1u << SDA_PIN) | (1u << PEER_SDA)));
}
#elif defined(CC_ARCH_RP2)
static void drive(uint8_t pin, bool down) { gpio_set_dir(pin, down); }
static bool high(uint8_t pin) { return gpio_get(pin); }
#else
static void drive(uint8_t pin, bool down)
{
  if (down) DDRB |= _BV(pin);
  else DDRB &= ~_BV(pin);
}
static bool high(uint8_t pin) { return (PINB & _BV(pin)) != 0; }
#endif

static i2c_bus_t bus;
static i2c_soft_t lines;
static i2c_request_t requests[2];
static const uint8_t regs[] = { BOARD_REGISTER, BOARD_REGISTER + 1 };
static const uint8_t expected[] = {0xa5, 0xc3, 0x5a, 0x3c};
static uint8_t reply[4], recovered;
static void prepare()
{
#if !BOARD_MODEL
  for (uint8_t pin = SCL_PIN; pin <= PEER_SDA; ++pin) {
#if defined(CC_ARCH_RP2)
    gpio_init(pin);
    gpio_disable_pulls(pin);
    gpio_put(pin, false);
#else
    DDRB &= ~_BV(pin);
    PORTB &= ~_BV(pin);
#endif
  }
#endif
  lines.scl = SCL_PIN;
  lines.sda = SDA_PIN;
  lines.low = drive;
  lines.read = high;
  lines.time_us = clock_time;
  lines.half_us = 12;
  bus.driver = i2c_soft_driver;
  bus.context = &lines;
  for (uint8_t i = 0; i < 2; ++i) {
    requests[i].address = BOARD_ADDRESS;
    requests[i].tx = regs + i;
    requests[i].tx_len = 1;
    requests[i].rx = reply + 2 * i;
    requests[i].rx_len = 2;
    requests[i].timeout = 1000;
  }
}

#if !BOARD_EXTERNAL
static uint8_t stops;
static bool service_peripheral()
{
  static bool prev_scl = true, prev_sda = true, active;
  static uint8_t slot, bit, byte, starts;
  bool scl = high(PEER_SCL), sda = high(PEER_SDA);
  bool rising = !prev_scl && scl, falling = prev_scl && !scl;
  bool control = prev_scl && scl && prev_sda != sda;
  prev_scl = scl;
  prev_sda = sda;
  if (control) {
    if (!sda) {
      if (stops >= 2 || (active && slot != 2)) return false;
      if (!active) slot = starts = 0;
      active = true;
      bit = byte = 0;
      ++starts;
    } else {
      if (!active || starts != 2 || slot != 5) return false;
      active = false;
      ++stops;
    }
  } else if (active && rising && slot < 5) {
    if (bit < 8) {
      byte = (uint8_t)((byte << 1) | sda);
      ++bit;
    } else {
      uint8_t want = slot == 1 ? regs[stops] : slot < 3 ?
          (BOARD_ADDRESS << 1) | (slot == 2) : expected[2 * stops + slot - 3];
      if (byte != want || sda != (slot == 4)) return false;
      ++slot;
      bit = byte = 0;
    }
  } else if (active && falling) {
    bool ack = slot < 3 && bit == 8;
    bool data = slot >= 3 && slot < 5 && bit < 8 &&
                !(expected[2 * stops + slot - 3] & (0x80u >> bit));
    drive(PEER_SDA, ack || data);
  }
  return true;
}
#endif

static uint8_t advance_probe(uint32_t now)
{
  enum { HOLD, CANCEL, TIMEOUT_WAIT, IDLE, CLEAR, RELEASE_DATA, READS };
  static uint8_t phase;
  static uint32_t since;
  static bool previous;
  i2c_request_t *a = requests, *b = requests + 1;
  switch (phase) {
    case HOLD:
      if (!high(SCL_PIN) || !high(SDA_PIN)) return ERR_BUS_ERROR;
      drive(PEER_SCL, true);
      if (i2c_submit(&bus, a) || i2c_submit(&bus, b)) return ERR_BUS_ERROR;
      i2c_step(&bus, now);
      since = now;
      phase = CANCEL;
      break;
    case CANCEL:
      if (high(SCL_PIN) || bus.head != a || bus.tail != b) return ERR_BUS_ERROR;
      if (now - since < 100) break;
      i2c_cancel(b);
      if (b->status != ERR_PROC_CANCELLED || i2c_submit(&bus, b)) return ERR_BUS_ERROR;
      i2c_cancel(a);
      if (a->status != ERR_PROC_CANCELLED || bus.head != b) return ERR_BUS_ERROR;
      phase = TIMEOUT_WAIT;
      break;
    case TIMEOUT_WAIT:
      i2c_step(&bus, now);
      if (b->bus) break;
      drive(PEER_SCL, false);
      if (b->status != ERR_BUS_TIMEOUT) return ERR_BUS_ERROR;
      since = now;
      phase = IDLE;
      break;
    case IDLE:
      if (now - since < 50) break;
      if (!high(SCL_PIN) || !high(SDA_PIN)) return ERR_BUS_ERROR;
      drive(PEER_SDA, true);
      previous = true;
      a->timeout = b->timeout = 30000;
      if (i2c_submit(&bus, a) || i2c_submit(&bus, b)) return ERR_BUS_ERROR;
      phase = CLEAR;
      break;
    case CLEAR: {
      i2c_step(&bus, now);
      bool level = high(PEER_SCL);
      if (!a->bus) return ERR_BUS_ERROR;
      if (!previous && level && ++recovered == 3) {
        if (lines.pulses != 3) return ERR_BUS_ERROR;
        since = clock_time();
        phase = RELEASE_DATA;
      }
      previous = level;
      break;
    }
    case RELEASE_DATA:
      if (now - since < 10) break;
      drive(PEER_SDA, false);
      since = clock_time();
      phase = READS;
      break;
    case READS:
      if (now - since < lines.half_us) break;
      i2c_step(&bus, now);
#if !BOARD_EXTERNAL
      if (!service_peripheral()) return ERR_BUS_ERROR;
#endif
      if (bus.head) break;
      if (a->status || b->status || !high(SDA_PIN) || !high(SCL_PIN)) return ERR_BUS_ERROR;
#if !BOARD_EXTERNAL
      if (stops != 2) return ERR_BUS_ERROR;
      for (uint8_t i = 0; i < 4; ++i)
        if (reply[i] != expected[i]) return ERR_BUS_ERROR;
#endif
      return ERR_SUCCESS;
  }
  return ERR_YIELDING;
}

static void release_probe()
{
  for (uint8_t pin = SCL_PIN; pin <= PEER_SDA; ++pin) drive(pin, false);
}
