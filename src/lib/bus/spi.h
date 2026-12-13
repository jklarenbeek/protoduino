#ifndef PROTODUINO_LIB_BUS_SPI_H
#define PROTODUINO_LIB_BUS_SPI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/errors.h>

typedef struct {
  uint32_t hz;        /* maximum clock rate */
  uint8_t cs, mode;   /* controller-specific select, CPOL:CPHA in bits 1:0 */
  bool lsb_first;
} spi_device_t;

/* SELECT configures the controller before asserting CS. A failed SELECT
 * must leave CS inactive. EXCHANGE sends out and returns one byte in *in.
 * ERR_YIELDING requests a POLL, never a second issue. Do not retain in.
 * RELEASE ends a successful transfer. ABORT must detach synchronously
 * even if a command is pending. No driver call may wait for readiness. */
enum { SPI_SELECT = 1, SPI_EXCHANGE, SPI_RELEASE, SPI_POLL, SPI_ABORT };
typedef uint8_t (*spi_driver_t)(void *context, const spi_device_t *device,
                                uint8_t op, uint8_t out, uint8_t *in);

typedef struct spi_bus spi_bus_t;
typedef struct spi_request spi_request_t;

/* Zero-initialize both objects. One cooperative owner per controller.
 * Keep device, request and buffers alive until status leaves ERR_YIELDING.
 * Use disjoint buffers or tx == rx for an in-place exchange. */
struct spi_request {
  const spi_device_t *device;
  const uint8_t *tx;
  uint8_t *rx;
  uint32_t timeout;  /* from first service, same units as now */
  uint16_t length;   /* bytes clocked in each direction */
  uint8_t fill;      /* sent when tx is NULL */
  uint8_t status;
  spi_bus_t *bus;
  spi_request_t *prev, *next;
};

struct spi_bus {
  spi_driver_t driver;
  void *context;
  spi_request_t *head, *tail;
  uint32_t started;
  uint16_t pos;
  uint8_t phase, error;
  bool polling;
};

static inline uint8_t spi_submit(spi_bus_t *bus, spi_request_t *r)
{
  if (!bus || !r || !bus->driver) return ERR_ARG_INVALID;
  if (r->bus) return ERR_IO_BUSY;
  if (!r->device || !r->device->hz || r->device->mode > 3 ||
      !r->timeout || !r->length || (!r->tx && !r->rx))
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

static inline void spi_unlink(spi_request_t *r, uint8_t status)
{
  spi_bus_t *bus = r->bus;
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

static inline void spi_cancel(spi_request_t *r)
{
  if (!r || !r->bus) return;
  spi_bus_t *bus = r->bus;
  if (bus->head == r && bus->phase)
    bus->driver(bus->context, r->device, SPI_ABORT, 0, NULL);
  spi_unlink(r, ERR_PROC_CANCELLED);
}

/* At most one command or poll per call. Even a failed exchange keeps
 * ownership until the driver has dropped CS and discarded pending I/O. */
static inline void spi_step(spi_bus_t *bus, uint32_t now)
{
  spi_request_t *r = bus->head;
  if (!r || !bus->driver) return;
  if (!bus->phase) {
    bus->started = now;
    bus->pos = 0;
    bus->phase = SPI_SELECT;
    bus->polling = false;
  } else if (bus->phase != SPI_ABORT && (uint32_t)(now - bus->started) >= r->timeout) {
    bus->phase = SPI_ABORT;
    bus->error = ERR_BUS_TIMEOUT;
  }
  if (bus->phase == SPI_ABORT) {
    bus->driver(bus->context, r->device, SPI_ABORT, 0, NULL);
    spi_unlink(r, bus->error);
    return;
  }

  uint8_t in, out = 0;
  uint8_t op = bus->polling ? (uint8_t)SPI_POLL : bus->phase;
  if (op == SPI_EXCHANGE) out = r->tx ? r->tx[bus->pos] : r->fill;
  uint8_t status = bus->driver(bus->context, r->device, op, out,
                               bus->phase == SPI_EXCHANGE ? &in : NULL);
  bus->polling = status == ERR_YIELDING;
  if (bus->polling) return;
  if (status != ERR_SUCCESS) {
    if (bus->phase == SPI_SELECT) spi_unlink(r, status);
    else {
      bus->error = status;
      bus->phase = SPI_ABORT;
    }
    return;
  }

  switch (bus->phase) {
    case SPI_SELECT:
      bus->phase = SPI_EXCHANGE;
      break;
    case SPI_EXCHANGE:
      if (r->rx) r->rx[bus->pos] = in;
      if (++bus->pos == r->length) bus->phase = SPI_RELEASE;
      break;
    case SPI_RELEASE:
      spi_unlink(r, ERR_SUCCESS);
      break;
  }
}

#endif
