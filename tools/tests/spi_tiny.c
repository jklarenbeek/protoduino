/* Two clients without a scheduler. Cancel a delayed exchange, then
 * finish the other client's byte in place on the released controller. */
#include <lib/bus/spi.h>

static spi_bus_t bus;
static spi_request_t a, b;
static const spi_device_t slow = {1000, 1, 0, false};
static const spi_device_t fast = {50000, 2, 3, true};
static uint8_t selected, byte = 0xd5;
static volatile uint8_t result;

static uint8_t device(void *ctx, const spi_device_t *cfg, uint8_t op,
                      uint8_t out, uint8_t *in)
{
  (void)ctx;
  switch (op) {
    case SPI_SELECT:
      if (selected) return ERR_BUS_ERROR;
      selected = cfg->cs;
      return ERR_SUCCESS;
    case SPI_EXCHANGE:
      if (selected == 1) return ERR_YIELDING;
      *in = (uint8_t)~out;
      return ERR_SUCCESS;
    case SPI_ABORT:
    case SPI_RELEASE:
      selected = 0;
      return ERR_SUCCESS;
    default: return ERR_BUS_ERROR;
  }
}

int main(void)
{
  bus.driver = device;
  a.device = &slow;
  b.device = &fast;
  a.tx = b.tx = b.rx = &byte;
  a.length = b.length = 1;
  a.timeout = b.timeout = 4;
  if (!spi_submit(&bus, &a) && !spi_submit(&bus, &b)) {
    spi_step(&bus, 0);
    spi_step(&bus, 1);
    spi_cancel(&a);
    for (uint8_t i = 2; i < 5; ++i) spi_step(&bus, i);
    if (a.status == ERR_PROC_CANCELLED && !b.status && !selected && !bus.head)
      result = byte;
  }
  __asm__ volatile (".global spi_done\nspi_done:\n\tnop" ::: "memory");
  for (;;) {}
}
