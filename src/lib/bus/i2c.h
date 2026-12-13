#ifndef PROTODUINO_LIB_BUS_I2C_H
#define PROTODUINO_LIB_BUS_I2C_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/errors.h>

/* Each command is issued once. ERR_YIELDING asks for I2C_POLL on the
 * next step. A read stores one byte in *in only on ERR_SUCCESS. Never
 * retain in. A NACK leads to STOP. On other errors the driver must
 * release the controller itself (no STOP after lost arbitration).
 * I2C_ABORT must detach immediately, even during a pending command. */
enum {
  I2C_START_WRITE = 1, I2C_START_READ, I2C_RESTART_READ,  /* out = 7-bit address */
  I2C_WRITE,                                             /* out = byte */
  I2C_READ_ACK, I2C_READ_NACK,                           /* in = destination */
  I2C_STOP, I2C_POLL, I2C_ABORT
};
typedef uint8_t (*i2c_driver_t)(void *context, uint8_t op, uint8_t out, uint8_t *in);

typedef struct i2c_bus i2c_bus_t;
typedef struct i2c_request i2c_request_t;

/* Zero-initialize both objects. One cooperative owner per controller.
 * The request and its buffers stay with the bus while status is
 * ERR_YIELDING. Queue links live in the request, so there is no pool. */
struct i2c_request {
  const uint8_t *tx;
  uint8_t *rx;
  uint32_t timeout;  /* from first service, in the same units as now */
  uint8_t address, tx_len, rx_len, status;
  i2c_bus_t *bus;
  i2c_request_t *prev, *next;
};

struct i2c_bus {
  i2c_driver_t driver;
  void *context;
  i2c_request_t *head, *tail;
  uint32_t started;
  uint8_t phase, pos, result;
  bool polling;
};

/* Queue a write, read or write followed by a repeated START and read.
 * A rejected submission leaves the request unchanged. */
static inline uint8_t i2c_submit(i2c_bus_t *bus, i2c_request_t *r)
{
  if (!bus || !r || !bus->driver) return ERR_ARG_INVALID;
  if (r->bus) return ERR_IO_BUSY;
  if (r->address > 0x7f || !r->timeout || !(r->tx_len || r->rx_len) ||
      (r->tx_len && !r->tx) || (r->rx_len && !r->rx))
    return ERR_ARG_INVALID;

  r->bus = bus;
  r->prev = bus->tail;
  r->next = NULL;
  r->status = ERR_YIELDING;
  if (bus->tail) bus->tail->next = r;
  else bus->head = r;
  bus->tail = r;
  return ERR_SUCCESS;
}

static inline void i2c_unlink(i2c_request_t *r, uint8_t status)
{
  i2c_bus_t *bus = r->bus;
  if (r->prev) r->prev->next = r->next;
  else {
    bus->head = r->next;
    bus->phase = 0;
  }
  if (r->next) r->next->prev = r->prev;
  else bus->tail = r->prev;
  r->prev = r->next = NULL;
  r->bus = NULL;
  r->status = status;
}

/* Cancelling a waiter never touches the controller. */
static inline void i2c_cancel(i2c_request_t *r)
{
  if (!r || !r->bus) return;
  i2c_bus_t *bus = r->bus;
  if (bus->head == r && bus->phase)
    bus->driver(bus->context, I2C_ABORT, 0, NULL);
  i2c_unlink(r, ERR_PROC_CANCELLED);
}

/* At most one driver call, regardless of the queue or payload length. */
static inline void i2c_step(i2c_bus_t *bus, uint32_t now)
{
  i2c_request_t *r = bus->head;
  if (!r || !bus->driver) return;
  if (!bus->phase) {
    bus->started = now;
    bus->phase = r->tx_len ? I2C_START_WRITE : I2C_START_READ;
    bus->polling = false;
    bus->result = ERR_SUCCESS;
    bus->pos = 0;
  } else if ((uint32_t)(now - bus->started) >= r->timeout) {
    bus->driver(bus->context, I2C_ABORT, 0, NULL);
    i2c_unlink(r, ERR_BUS_TIMEOUT);
    return;
  }

  uint8_t phase = bus->phase;
  uint8_t out = phase == I2C_WRITE ? r->tx[bus->pos] : r->address;
  uint8_t *in = (phase == I2C_READ_ACK || phase == I2C_READ_NACK)
                ? r->rx + bus->pos : NULL;
  uint8_t op = bus->polling ? (uint8_t)I2C_POLL : phase;
  uint8_t status = bus->driver(bus->context, op, out, in);
  bus->polling = status == ERR_YIELDING;
  if (bus->polling) return;
  if (status == ERR_BUS_NACK && phase != I2C_STOP) {
    bus->result = status;
    bus->phase = I2C_STOP;
    return;
  }
  if (status != ERR_SUCCESS) {
    i2c_unlink(r, status);
    return;
  }

  switch (phase) {
    case I2C_START_WRITE:
      bus->phase = I2C_WRITE;
      break;
    case I2C_WRITE:
      if (++bus->pos == r->tx_len)
        bus->phase = r->rx_len ? I2C_RESTART_READ : I2C_STOP;
      break;
    case I2C_START_READ:
    case I2C_RESTART_READ:
      bus->pos = 0;
      bus->phase = r->rx_len == 1 ? I2C_READ_NACK : I2C_READ_ACK;
      break;
    case I2C_READ_ACK:
      if (++bus->pos == r->rx_len - 1) bus->phase = I2C_READ_NACK;
      break;
    case I2C_READ_NACK:
      bus->phase = I2C_STOP;
      break;
    case I2C_STOP:
      i2c_unlink(r, bus->result);
      break;
  }
}

#endif
