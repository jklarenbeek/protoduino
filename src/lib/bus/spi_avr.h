#ifndef PROTODUINO_LIB_SPI_AVR_H
#define PROTODUINO_LIB_SPI_AVR_H
#include "spi.h"
#include <avr/io.h>
#if !defined(SPCR) || !defined(SPSR) || !defined(SPDR) || !defined(F_CPU)
#error "Use a classic AVR SPI controller and supply F_CPU"
#endif

/* Exclusive, polled master. Configure SS, SCK and MOSI as outputs and
 * MISO as input before use. The application owns the select pin mapping. */
typedef struct {
  void (*select)(uint8_t cs, bool active);
} spi_avr_t;

static inline uint8_t spi_avr_driver(void *ctx, const spi_device_t *dev,
                                     uint8_t op, uint8_t out, uint8_t *in)
{
  spi_avr_t *s = (spi_avr_t *)ctx;
  if (!s || !s->select || !dev) return ERR_ARG_INVALID;
  switch (op) {
    case SPI_SELECT: {
      if (!dev->hz || dev->mode > 3) return ERR_ARG_INVALID;
      /* Divide by 2, 4, 8, 16, 32, 64 or 128. Round frequency up
       * when checking the limit, including nonstandard CPU clocks. */
      uint32_t rate = F_CPU;
      uint8_t index = 0;
      for (;;) {
        rate = (rate + 1) >> 1;
        if (rate <= dev->hz) break;
        if (++index == 7) return ERR_ARG_INVALID;
      }
      SPCR = 0;
      (void)SPSR;
      (void)SPDR;
      SPSR = !(index & 1) && index != 6 ? _BV(SPI2X) : 0;
      SPCR = _BV(SPE) | _BV(MSTR) | (dev->lsb_first ? _BV(DORD) : 0) |
             (dev->mode & 2 ? _BV(CPOL) : 0) | (dev->mode & 1 ? _BV(CPHA) : 0) |
             ((index >> 1) << SPR0);
      s->select(dev->cs, true);
      return ERR_SUCCESS;
    }
    case SPI_EXCHANGE:
      if (!(SPCR & _BV(MSTR))) return ERR_BUS_ERROR;
      SPDR = out;
      return ERR_YIELDING;
    case SPI_POLL: {
      uint8_t status = SPSR;
      if (!(SPCR & _BV(MSTR)) || (status & _BV(WCOL))) return ERR_BUS_ERROR;
      if (!(status & _BV(SPIF))) return ERR_YIELDING;
      *in = SPDR;
      return ERR_SUCCESS;
    }
    case SPI_RELEASE:
      s->select(dev->cs, false);
      return ERR_SUCCESS;
    case SPI_ABORT:
      s->select(dev->cs, false);
      SPCR = 0;
      (void)SPSR;
      (void)SPDR;
      return ERR_SUCCESS;
    default: return ERR_ARG_INVALID;
  }
}
#endif
