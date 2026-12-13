#ifndef PROTODUINO_LIB_SSD1306_H
#define PROTODUINO_LIB_SSD1306_H
#include <lib/bus/i2c.h>

/* Stream vertical groups of eight pixels, bit 0 at the top. The panel
 * owner supplies its power/reset sequence and renderer. One renderer
 * call per chunk. Keep its context stable until completion or cancel. */
#ifndef SSD1306_CONF_CHUNK
#define SSD1306_CONF_CHUNK 16
#endif
#if SSD1306_CONF_CHUNK < 1 || SSD1306_CONF_CHUNK > 128
#error "SSD1306_CONF_CHUNK must be 1..128"
#endif
typedef void (*ssd1306_render_t)(void *ctx, uint8_t page, uint8_t x,
                                uint8_t *dst, uint8_t length);
typedef struct {
  i2c_request_t request;
  i2c_bus_t *owner;
  ssd1306_render_t render;
  void *context;
  uint8_t width, pages, page, x;
  uint8_t tx[SSD1306_CONF_CHUNK < 5 ? 6 : SSD1306_CONF_CHUNK + 1];
} ssd1306_t;

static inline uint8_t ssd1306_position(ssd1306_t *d)
{
  d->tx[0] = 0; /* command stream, page mode, page number, column zero */
  d->tx[1] = 0x20;
  d->tx[2] = 0x02;
  d->tx[3] = 0xb0 | d->page;
  d->tx[4] = 0;
  d->tx[5] = 0x10;
  d->request.tx_len = 6;
  return i2c_submit(d->owner, &d->request);
}

static inline uint8_t ssd1306_begin(ssd1306_t *d, i2c_bus_t *bus, uint8_t address,
                                     uint8_t width, uint8_t pages, uint32_t timeout,
                                     ssd1306_render_t render, void *ctx)
{
  if (!d || !render || !width || width > 128 || !pages || pages > 8 ||
      (address != 0x3c && address != 0x3d)) return ERR_ARG_INVALID;
  if (d->owner || d->request.bus) return ERR_IO_BUSY;
  d->owner = bus;
  d->width = width;
  d->pages = pages;
  d->page = d->x = 0;
  d->render = render;
  d->context = ctx;
  d->request.timeout = timeout;
  d->request.address = address;
  d->request.tx = d->tx;
  d->request.rx_len = 0;
  uint8_t rc = ssd1306_position(d);
  if (rc != ERR_SUCCESS) d->owner = NULL;
  return rc;
}

static inline void ssd1306_cancel(ssd1306_t *d)
{
  i2c_cancel(&d->request);
  d->owner = NULL;
}

static inline uint8_t ssd1306_step(ssd1306_t *d)
{
  if (!d || !d->owner) return ERR_ARG_INVALID;
  if (d->request.bus) return ERR_YIELDING;
  uint8_t rc = d->request.status;
  if (rc == ERR_SUCCESS) {
    if (d->x == d->width) {
      if (++d->page == d->pages) {
        d->owner = NULL;
        return ERR_SUCCESS;
      }
      d->x = 0;
      rc = ssd1306_position(d);
    } else {
      uint8_t n = d->width - d->x;
      if (n > SSD1306_CONF_CHUNK) n = SSD1306_CONF_CHUNK;
      d->tx[0] = 0x40;
      d->render(d->context, d->page, d->x, d->tx + 1, n);
      d->x += n;
      d->request.tx_len = n + 1;
      rc = i2c_submit(d->owner, &d->request);
    }
    if (rc == ERR_SUCCESS) return ERR_YIELDING;
  }
  d->owner = NULL;
  return rc;
}
#endif
