#ifndef PROTODUINO_LIB_BUS_SPI_SOFT_H
#define PROTODUINO_LIB_BUS_SPI_SOFT_H

#include <lib/bus/spi.h>

/* Low-speed, active-low software SPI. Configure the pins before use.
 * Set all chip selects high. Give each bus its own zeroed instance.
 * The clock callback must return a wrapping count of microseconds. */
typedef struct {
  void (*write)(uint8_t pin, bool level);
  bool (*read)(uint8_t pin);
  uint32_t (*time_us)(void);
  uint8_t sck, mosi, miso;

  uint32_t half_us, last;
  uint8_t out, in, mask;
  bool leading;
} spi_soft_t;

static inline uint8_t spi_soft_driver(void *context, const spi_device_t *device,
                                      uint8_t op, uint8_t out, uint8_t *in)
{
  spi_soft_t *s = (spi_soft_t *)context;
  bool idle = (device->mode & 2) != 0;
  bool late = (device->mode & 1) != 0;
  switch (op) {
    case SPI_SELECT:
      if (!s || !s->write || !s->read || !s->time_us ||
          s->mosi == s->miso || s->sck == s->mosi || s->sck == s->miso ||
          device->cs == s->sck || device->cs == s->mosi || device->cs == s->miso)
        return ERR_ARG_INVALID;
      s->half_us = 1 + 499999UL / device->hz;
      s->write(s->sck, idle);
      s->write(device->cs, false);
      return ERR_SUCCESS;
    case SPI_EXCHANGE:
      s->out = out;
      s->in = 0;
      s->mask = device->lsb_first ? 1 : 0x80;
      s->leading = true;
      if (!late) s->write(s->mosi, (out & s->mask) != 0);
      s->last = s->time_us();
      return ERR_YIELDING;
    case SPI_POLL:
    case SPI_RELEASE:
      if ((uint32_t)(s->time_us() - s->last) < s->half_us) return ERR_YIELDING;
      if (!s->mask) {  /* hold CS after the final trailing edge */
        s->write(device->cs, true);
        return ERR_SUCCESS;
      }
      break;
    case SPI_ABORT:
      s->write(device->cs, true);
      s->write(s->sck, idle);
      return ERR_SUCCESS;
    default:
      return ERR_ARG_INVALID;
  }

  /* Take a single edge. Schedule from the actual edge time so a delayed
   * poll stretches the clock without compressing the following pulse. */
  s->write(s->sck, idle != s->leading);
  if (s->leading != late && s->read(s->miso)) s->in |= s->mask;
  if (!s->leading)
    s->mask = (uint8_t)(device->lsb_first ? s->mask << 1 : s->mask >> 1);
  if (s->mask && s->leading == late)
    s->write(s->mosi, (s->out & s->mask) != 0);
  s->leading = !s->leading;
  s->last = s->time_us();
  if (s->mask) return ERR_YIELDING;
  *in = s->in;
  return ERR_SUCCESS;
}

#endif
