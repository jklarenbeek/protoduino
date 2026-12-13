#ifndef PROTODUINO_LIB_I2C_SOFT_H
#define PROTODUINO_LIB_I2C_SOFT_H
#include "i2c.h"

/* Single-controller, standard-mode GPIO. Both pins are open drain with
 * external pull-ups. low(pin, false) releases the line, never drives high.
 * One context per bus. Use a single wrapping microsecond timebase. */
#ifndef I2C_SOFT_CONF_CLEAR
#define I2C_SOFT_CONF_CLEAR 0
#endif
typedef struct {
  void (*low)(uint8_t pin, bool pull_low);
  bool (*read)(uint8_t pin);
  uint32_t (*time_us)(void);
  uint8_t scl, sda;
  uint16_t half_us;
  uint32_t last;
  uint8_t phase, op, byte, bit;
#if I2C_SOFT_CONF_CLEAR
  uint8_t pulses;
#endif
} i2c_soft_t;

enum {
  I2CS_IDLE, I2CS_BUS, I2CS_START, I2CS_RAISE, I2CS_STRETCH, I2CS_FALL,
  I2CS_RESTART, I2CS_STOP, I2CS_FREE, I2CS_CLEAR
};

static inline uint8_t i2c_soft_detach(i2c_soft_t *s, uint8_t status)
{
  s->low(s->sda, false);
  s->low(s->scl, false);
  s->phase = I2CS_IDLE;
  return status;
}

static inline bool i2c_soft_reading(const i2c_soft_t *s)
{
  return s->op == I2C_READ_ACK || s->op == I2C_READ_NACK;
}

/* Prepare data only while SCL is low. Release the ninth bit for a
 * peripheral ACK on writes, or actively ACK all but the final read. */
static inline void i2c_soft_bit(i2c_soft_t *s)
{
  bool low = s->bit == 8 ? s->op == I2C_READ_ACK :
             !i2c_soft_reading(s) && !(s->byte & (0x80u >> s->bit));
  s->low(s->sda, low);
  s->phase = I2CS_RAISE;
}

static inline uint8_t i2c_soft_driver(void *ctx, uint8_t op, uint8_t out, uint8_t *in)
{
  i2c_soft_t *s = (i2c_soft_t *)ctx;
  if (!s || !s->low || !s->read || !s->time_us || s->sda == s->scl || s->half_us < 5)
    return ERR_ARG_INVALID;
  if (op == I2C_ABORT) return i2c_soft_detach(s, ERR_SUCCESS);
  uint32_t now = s->time_us();
  if (op != I2C_POLL) {
    if (s->phase != I2CS_IDLE) return ERR_IO_BUSY;
    s->last = now;
    s->op = op;
    s->bit = 0;
    s->byte = 0;
    switch (op) {
      case I2C_START_WRITE: case I2C_START_READ: case I2C_RESTART_READ:
        s->byte = (uint8_t)((out << 1) | (op != I2C_START_WRITE));
        s->low(s->sda, false);
        if (op == I2C_RESTART_READ) s->phase = I2CS_RAISE;
        else {
          s->low(s->scl, false);
          s->phase = I2CS_BUS;
#if I2C_SOFT_CONF_CLEAR
          s->pulses = 0;
#endif
        }
        break;
      case I2C_WRITE:
        s->byte = out;
        i2c_soft_bit(s);
        break;
      case I2C_READ_ACK: case I2C_READ_NACK:
        i2c_soft_bit(s);
        break;
      case I2C_STOP:
        s->low(s->sda, true);
        s->phase = I2CS_RAISE;
        break;
      default: return i2c_soft_detach(s, ERR_ARG_INVALID);
    }
    return ERR_YIELDING;
  }

  if (s->phase == I2CS_STRETCH) {
    if (!s->read(s->scl)) return ERR_YIELDING;
    s->last = now;
    if (s->op == I2C_STOP) s->phase = I2CS_STOP;
    else if (s->op == I2C_RESTART_READ && s->bit == 0) s->phase = I2CS_RESTART;
    else s->phase = I2CS_FALL;
    return ERR_YIELDING;
  }
  if ((uint32_t)(now - s->last) < s->half_us) return ERR_YIELDING;
  s->last = now;
  switch (s->phase) {
    case I2CS_BUS:
    case I2CS_RESTART:
      if (!s->read(s->scl)) return ERR_YIELDING;
      if (!s->read(s->sda)) {
#if I2C_SOFT_CONF_CLEAR
        if (s->phase == I2CS_BUS && s->pulses < 9) {
          ++s->pulses;
          s->low(s->scl, true);
          s->phase = I2CS_CLEAR;
          return ERR_YIELDING;
        }
#endif
        return i2c_soft_detach(s, ERR_IO_BUSY);
      }
      s->low(s->sda, true);
      s->phase = I2CS_START;
      break;
#if I2C_SOFT_CONF_CLEAR
    case I2CS_CLEAR:
      s->low(s->scl, false);
      s->phase = I2CS_BUS;
      break;
#endif
    case I2CS_START:
      s->low(s->scl, true);
      if (s->op == I2C_RESTART_READ) s->op = I2C_START_READ;
      i2c_soft_bit(s);
      break;
    case I2CS_RAISE:
      s->low(s->scl, false);
      s->phase = I2CS_STRETCH;
      break;
    case I2CS_FALL: {
      bool high = s->read(s->sda);
      bool rx = i2c_soft_reading(s);
      if (s->bit < 8) {
        if (rx) s->byte = (uint8_t)((s->byte << 1) | high);
        else if (!high && (s->byte & (0x80u >> s->bit)))
          return i2c_soft_detach(s, ERR_BUS_ARBITRATION);
      }
      s->low(s->scl, true);
      if (++s->bit == 9) {
        s->phase = I2CS_IDLE;
        if (!rx && high) return ERR_BUS_NACK;
        if (rx) *in = s->byte;
        return ERR_SUCCESS;
      }
      i2c_soft_bit(s);
      break;
    }
    case I2CS_STOP:
      s->low(s->sda, false);
      s->phase = I2CS_FREE;
      break;
    case I2CS_FREE:
      return i2c_soft_detach(s, s->read(s->sda) ? ERR_SUCCESS : ERR_BUS_ERROR);
    default: return i2c_soft_detach(s, ERR_ARG_INVALID);
  }
  return ERR_YIELDING;
}
#endif
