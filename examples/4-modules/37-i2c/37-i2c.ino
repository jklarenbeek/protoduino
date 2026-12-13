/* Share a simulated register device. No wiring or Wire library needed.
 * Queue a write at register 0, then read the same bytes with a repeated
 * START. UART0 prints "24°C" once at 9600 baud, or '?' on failure. */
#define TICK_CONF_MILLIS 1
#include <protoduino.h>
#include <sys/tick.h>
#include <sys/uart.h>
#include <mod/i2c.h>

PROCESS_INSTANCE(i2c, worker);
static i2c_request_t writer, reader;
static const uint8_t message[] = {0, '2', '4', 0xc2, 0xb0, 'C', '\n'};
static uint8_t reply[sizeof(message) - 1], sent;
static bool queued;

/* The first byte after addressing for write selects a register. */
static uint8_t device(void *, uint8_t op, uint8_t out, uint8_t *in)
{
  static uint8_t cells[8], index;
  static bool select_register;
  switch (op) {
    case I2C_START_WRITE:
      select_register = true;
      return out == 0x48 ? ERR_SUCCESS : ERR_BUS_NACK;
    case I2C_START_READ:
    case I2C_RESTART_READ:
      return out == 0x48 ? ERR_SUCCESS : ERR_BUS_NACK;
    case I2C_WRITE:
      if (select_register) {
        index = out;
        select_register = false;
      } else {
        if (index >= sizeof(cells)) return ERR_BUS_NACK;
        cells[index++] = out;
      }
      return ERR_SUCCESS;
    case I2C_READ_ACK:
    case I2C_READ_NACK:
      if (index >= sizeof(cells)) return ERR_BUS_ERROR;
      *in = cells[index++];
      return ERR_SUCCESS;
    case I2C_STOP:
    case I2C_ABORT:
      return ERR_SUCCESS;
    default: return ERR_BUS_ERROR;
  }
}

void setup()
{
  process_init(NULL);
  uart0_open(UART_BAUD_9600);
  process_new(&process_type_i2c, &worker);
  worker.bus.driver = device;
  writer.address = reader.address = 0x48;
  writer.timeout = reader.timeout = 30000;  // microseconds per transfer
  writer.tx = reader.tx = message;
  writer.tx_len = sizeof(message);
  reader.tx_len = 1;                       // register number only
  reader.rx = reply;
  reader.rx_len = sizeof(reply);
  queued = i2c_submit(&worker.bus, &writer) == ERR_SUCCESS &&
           i2c_submit(&worker.bus, &reader) == ERR_SUCCESS;
  tick_start();
}

void loop()
{
  process_run();
  tick_run();
  if (reader.status == ERR_YIELDING || sent == sizeof(reply) || !uart0_tx_is_available())
    return;
  if (!queued || writer.status || reader.status) {
    uart0_tx_write8('?');
    sent = sizeof(reply);
  } else {
    uart0_tx_write8(reply[sent++]);
  }
}
