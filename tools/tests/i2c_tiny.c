/* No scheduler. A missing device releases the controller before a
 * second client reads a register at another address. */
#include <lib/bus/i2c.h>

static i2c_bus_t bus;
static i2c_request_t missing, reader;
static uint8_t reg = 3, reply;
static volatile uint8_t result;

static uint8_t device(void *context, uint8_t op, uint8_t out, uint8_t *in)
{
  (void)context;
  switch (op) {
    case I2C_START_READ:
    case I2C_START_WRITE:
    case I2C_RESTART_READ: return out == 0x48 ? ERR_SUCCESS : ERR_BUS_NACK;
    case I2C_WRITE: return out == 3 ? ERR_SUCCESS : ERR_BUS_NACK;
    case I2C_READ_NACK: *in = 42; return ERR_SUCCESS;
    case I2C_STOP: return ERR_SUCCESS;
    default: return ERR_BUS_ERROR;
  }
}

int main(void)
{
  bus.driver = device;
  missing.address = 0x49;
  reader.address = 0x48;
  reader.tx = &reg;
  reader.tx_len = 1;
  reader.rx = missing.rx = &reply;
  reader.rx_len = missing.rx_len = 1;
  reader.timeout = missing.timeout = 5;
  if (!i2c_submit(&bus, &missing) && !i2c_submit(&bus, &reader)) {
    for (uint8_t tick = 0; tick < 7; ++tick) i2c_step(&bus, tick);
    if (missing.status == ERR_BUS_NACK && !reader.status && !bus.head)
      result = reply;
  }
  __asm__ volatile (".global i2c_done\ni2c_done:\n\tnop" ::: "memory");
  for (;;) {}
}
