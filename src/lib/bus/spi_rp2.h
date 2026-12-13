#ifndef PROTODUINO_LIB_SPI_RP2_H
#define PROTODUINO_LIB_SPI_RP2_H
#include "spi.h"
#include <hardware/resets.h>
#include <hardware/structs/spi.h>

/* Exclusive PL022 controller. Set the pin functions, peripheral clock
 * frequency and active-low select mapping before accepting requests. */
typedef struct {
  spi_hw_t *hw;
  uint32_t peripheral_hz;
  void (*select)(uint8_t cs, bool active);
  bool internal_loopback, starting;
} spi_rp2_t;

static inline uint8_t spi_rp2_reverse(uint8_t v)
{
  v = (uint8_t)((v << 4) | (v >> 4));
  v = (uint8_t)(((v & 0x33) << 2) | ((v >> 2) & 0x33));
  return (uint8_t)(((v & 0x55) << 1) | ((v >> 1) & 0x55));
}

static inline uint8_t spi_rp2_driver(void *ctx, const spi_device_t *dev,
                                    uint8_t op, uint8_t out, uint8_t *in)
{
  spi_rp2_t *s = (spi_rp2_t *)ctx;
  if (!s || !dev || !s->select || (s->hw != spi0_hw && s->hw != spi1_hw))
    return ERR_ARG_INVALID;
  spi_hw_t *hw = s->hw;
  uint32_t mask = hw == spi0_hw ? RESETS_RESET_SPI0_BITS : RESETS_RESET_SPI1_BITS;
  switch (op) {
    case SPI_SELECT:
      if (!s->peripheral_hz || !dev->hz || dev->mode > 3) return ERR_ARG_INVALID;
      /* Reset both FIFOs, including any RX left by a cancelled client.
       * Completion is checked on a later pass, including the first use. */
      reset_block_mask(mask);
      unreset_block_mask(mask);
      s->starting = true;
      return ERR_YIELDING;
    case SPI_EXCHANGE:
      if (!(hw->sr & SPI_SSPSR_TNF_BITS)) return ERR_BUS_ERROR;
      hw->dr = dev->lsb_first ? spi_rp2_reverse(out) : out;
      return ERR_YIELDING;
    case SPI_POLL:
      if (s->starting) {
        if (!(resets_hw->reset_done & mask)) return ERR_YIELDING;
        s->starting = false;
        /* Round the required divider up. CPSR must be even, 2..254,
         * and the secondary divider ranges from 1 through 256. */
        uint32_t divisor = (s->peripheral_hz - 1) / dev->hz + 1;
        if (divisor > 254u * 256u) return ERR_ARG_INVALID;
        uint32_t pre = 2 * ((divisor + 511) / 512);
        uint32_t post_minus_one = (divisor - 1) / pre;
        hw->cpsr = pre;
        hw->cr0 = 7 | (post_minus_one << SPI_SSPCR0_SCR_LSB) |
                  ((dev->mode & 2) ? SPI_SSPCR0_SPO_BITS : 0) |
                  ((dev->mode & 1) ? SPI_SSPCR0_SPH_BITS : 0);
        hw->cr1 = SPI_SSPCR1_SSE_BITS | (s->internal_loopback ? SPI_SSPCR1_LBM_BITS : 0);
        s->select(dev->cs, true);
        return ERR_SUCCESS;
      }
      if (!(hw->sr & SPI_SSPSR_RNE_BITS) || (hw->sr & SPI_SSPSR_BSY_BITS))
        return ERR_YIELDING;
      {
        uint8_t byte = (uint8_t)hw->dr;
        *in = dev->lsb_first ? spi_rp2_reverse(byte) : byte;
      }
      return ERR_SUCCESS;
    case SPI_RELEASE:
      s->select(dev->cs, false);
      return ERR_SUCCESS;
    case SPI_ABORT:
      s->select(dev->cs, false);
      s->starting = false;
      reset_block_mask(mask);
      return ERR_SUCCESS;
    default: return ERR_ARG_INVALID;
  }
}
#endif
