/* A wired-AND peripheral model. Inspect the pins, never driver phases. */
#include <assert.h>
#include <string.h>
#include <lib/bus/i2c_soft.h>
enum { SCL, SDA };
static bool low[2], active, nack, collision, hold;
static uint8_t bytes[8], ack[8], word, bit, starts, stops, stretch, stuck, pulses;
static uint32_t now, raised;
static uint32_t time_us(void) { return now; }
static bool read_pin(uint8_t pin)
{
  if (low[pin]) return false;
  if (pin == SCL) {
    if (hold) return false;
    if (stretch) { --stretch; return false; }
    return true;
  }
  if (stuck) return false;
  if (!active) return true;
  if (word < 3) {
    if (bit == 8) return nack;
    if (collision) return false;
  }
  if (word == 3 && bit < 8) return (0xa5 & (0x80 >> bit)) != 0;
  if (word == 4 && bit < 8) return (0xc3 & (0x80 >> bit)) != 0;
  return true;
}
static void drive(uint8_t pin, bool down)
{
  if (low[pin] == down) return;
  if (pin == SDA && !low[SCL]) {
    if (down) { ++starts; active = true; bit = 0; }
    else { ++stops; active = false; }
  } else if (pin == SCL && !down) {
    if (stuck) { --stuck; ++pulses; }
    raised = now;
  } else if (pin == SCL && down && active && bit) {
    assert((uint32_t)(now - raised) >= 5);
  }
  low[pin] = down;
}
static bool sample(uint8_t pin)
{
  bool level = read_pin(pin);
  if (pin == SDA && active && !low[SCL]) {
    /* The extra rising edge preceding repeated START carries no data.
     * START immediately resets this unfinished byte. */
    assert(word < 8);
    if (!bit) bytes[word] = 0;
    if (bit < 8) bytes[word] = (uint8_t)((bytes[word] << 1) | level);
    else ack[word++] = level;
    if (++bit == 9) bit = 0;
  }
  return level;
}
static i2c_soft_t pins;
static i2c_bus_t bus;
static i2c_request_t request;
static uint8_t reg = 3, rx[2];
static void setup(void)
{
  memset(&pins, 0, sizeof(pins));
  memset(&bus, 0, sizeof(bus));
  memset(&request, 0, sizeof(request));
  active = low[SCL] = low[SDA] = nack = collision = hold = false;
  word = bit = starts = stops = stretch = stuck = pulses = 0;
  now = UINT32_MAX - 100;
  pins.low = drive;
  pins.read = sample;
  pins.time_us = time_us;
  pins.half_us = 5;
  pins.scl = SCL;
  pins.sda = SDA;
  bus.driver = i2c_soft_driver;
  bus.context = &pins;
  request.tx = &reg;
  request.tx_len = 1;
  request.address = 0x48;
  request.rx = rx;
  request.rx_len = 2;
  request.timeout = 8000;
  assert(i2c_submit(&bus, &request) == ERR_SUCCESS);
}
static uint8_t run(void)
{
  while (bus.head) i2c_step(&bus, ++now);
  assert(!low[SCL] && !low[SDA]);
  return request.status;
}
int main(void)
{
  setup();
  for (int i = 0; i < 50; ++i) i2c_step(&bus, ++now);
  stretch = 60;
  assert(run() == ERR_SUCCESS);
  assert(starts == 2 && stops == 1 && word == 5);
  assert(bytes[0] == 0x90 && bytes[1] == 3 && bytes[2] == 0x91);
  assert(rx[0] == 0xa5 && rx[1] == 0xc3 && !ack[3] && ack[4]);
  setup();
  nack = true;
  assert(run() == ERR_BUS_NACK && stops == 1);
  setup();
  collision = true;
  assert(run() == ERR_BUS_ARBITRATION && !stops);
  setup();
  hold = true;
  assert(run() == ERR_BUS_TIMEOUT);
  hold = false;
  assert(i2c_submit(&bus, &request) == ERR_SUCCESS && run() == ERR_SUCCESS);
  setup();
  for (int i = 0; i < 70; ++i) i2c_step(&bus, ++now);
  i2c_cancel(&request);
  assert(request.status == ERR_PROC_CANCELLED && !low[SCL] && !low[SDA]);
  setup();
  stuck = 3;
#if I2C_SOFT_CONF_CLEAR
  assert(run() == ERR_SUCCESS && pulses == 3);
  setup();
  stuck = 10;
  assert(run() == ERR_IO_BUSY && pulses == 9);
#else
  assert(run() == ERR_IO_BUSY && !pulses);
#endif
  return 0;
}
