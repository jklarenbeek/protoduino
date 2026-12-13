#include <assert.h>
#include <string.h>
#include <lib/bus/sht3x.h>
#include <lib/bus/ssd1306.h>

static i2c_bus_t bus;
static sht3x_t sensor;
static ssd1306_t display;
static uint8_t sample[] = {0x66,0x66,0x93,0x80,0,0xa2};
static uint8_t pixels[1024], tx[130], addr, n, read_pos, page, x;
static bool missing, stall, delayed;
static uint32_t now;
static int aborts, progress, transactions;

static uint8_t driver(void *ctx, uint8_t op, uint8_t value, uint8_t *in)
{
  (void)ctx;
  if (op == I2C_ABORT) { ++aborts; delayed = false; return ERR_SUCCESS; }
  if (op == I2C_START_WRITE || op == I2C_START_READ) {
    addr = value;
    read_pos = n = 0;
    if (missing && addr == 0x44) return ERR_BUS_NACK;
  } else if (op == I2C_WRITE) {
    assert(n < sizeof(tx));
    tx[n++] = value;
    if (addr == 0x3c) { delayed = true; return ERR_YIELDING; }
  } else if (op == I2C_POLL) {
    assert(delayed);
    if (stall) return ERR_YIELDING;
    delayed = false;
  } else if (op == I2C_READ_ACK || op == I2C_READ_NACK) {
    assert(read_pos < 6 && (read_pos == 5) == (op == I2C_READ_NACK));
    *in = sample[read_pos++];
  } else if (op == I2C_STOP && addr == 0x3c) {
    assert(n);
    ++transactions;
    if (sensor.phase == 2) ++progress;
    if (tx[0] == 0) {
      assert(n == 6 && tx[1] == 0x20 && tx[2] == 2 && tx[3] >= 0xb0 &&
             tx[3] <= 0xb7 && !tx[4] && tx[5] == 0x10);
      page = tx[3] & 7;
      x = 0;
    } else {
      assert(tx[0] == 0x40 && n <= SSD1306_CONF_CHUNK + 1 && x + n - 1 <= 128);
      memcpy(pixels + page * 128 + x, tx + 1, n - 1);
      x += n - 1;
    }
  } else if (op == I2C_STOP && n) assert(n == 2 && tx[0] == 0x24 && !tx[1]);
  return ERR_SUCCESS;
}

static void render(void *ctx, uint8_t p, uint8_t start, uint8_t *dst, uint8_t count)
{
  (void)ctx;
  while (count--) *dst++ = (uint8_t)(start++ ^ p);
}
static uint8_t start_display(void)
{
  return ssd1306_begin(&display, &bus, 0x3c, 128, 8, 5000, render, NULL);
}
static uint8_t measure(void)
{
  assert(sht3x_begin(&sensor, &bus, 0x44, 5000) == ERR_SUCCESS);
  uint8_t rc;
  do {
    i2c_step(&bus, now += 10);
    rc = sht3x_step(&sensor, now);
  } while (rc == ERR_YIELDING);
  return rc;
}
int main(void)
{
  bus.driver = driver;
  now = UINT32_MAX - 100;
  const uint8_t reference[] = {0xbe,0xef};
  assert(sht3x_crc(reference) == 0x92);
#if SHT3X_CONF_CALIBRATION
  sensor.temperature_offset = -50;
  sensor.humidity_offset = 100;
#endif
  assert(sht3x_begin(&sensor, &bus, 0x44, 5000) == ERR_SUCCESS);
  assert(sht3x_begin(&sensor, &bus, 0x44, 5000) == ERR_IO_BUSY);
  assert(start_display() == ERR_SUCCESS && start_display() == ERR_IO_BUSY);
  for (int turns = 0; sensor.phase || display.owner; ++turns) {
    assert(turns < 12000);
    i2c_step(&bus, now += 10);
    if (sensor.phase) {
      uint8_t rc = sht3x_step(&sensor, now);
      assert(rc == ERR_YIELDING || rc == ERR_SUCCESS);
      if (sensor.phase == 2) assert(!sensor.request.bus);
      if (!sensor.phase) assert((uint32_t)(now - sensor.started) >= SHT3X_CONF_CONVERSION_US);
    }
    if (display.owner) {
      uint8_t rc = ssd1306_step(&display);
      assert(rc == ERR_YIELDING || rc == ERR_SUCCESS);
    }
  }
  assert(progress && transactions == 8 * (1 + (127 + SSD1306_CONF_CHUNK) / SSD1306_CONF_CHUNK));
  for (int i = 0; i < 1024; ++i) assert(pixels[i] == ((i & 127) ^ (i >> 7)));
#if SHT3X_CONF_CALIBRATION
  assert(sensor.temperature == 2450 && sensor.humidity == 5100);
  sensor.temperature_offset = sensor.humidity_offset = 0;
#else
  assert(sensor.temperature == 2500 && sensor.humidity == 5000);
#endif
  missing = true;
  assert(measure() == ERR_BUS_NACK && !bus.head);
  missing = false;
  int16_t old = sensor.temperature;
  sample[5] ^= 1;
  assert(measure() == ERR_BIN_CHECKSUM && sensor.temperature == old);
  sample[5] ^= 1;
  assert(measure() == ERR_SUCCESS && sensor.temperature == 2500);
  stall = true;
  assert(start_display() == ERR_SUCCESS);
  while (display.request.bus) i2c_step(&bus, now += 10);
  assert(ssd1306_step(&display) == ERR_BUS_TIMEOUT && aborts == 1);
  assert(start_display() == ERR_SUCCESS);
  i2c_step(&bus, now);
  ssd1306_cancel(&display);
  assert(aborts == 2 && !bus.head);
  assert(sht3x_begin(&sensor, &bus, 0x45, 5000) == ERR_SUCCESS);
  while (sensor.request.bus) i2c_step(&bus, ++now);
  assert(sht3x_step(&sensor, now) == ERR_YIELDING);
  sht3x_cancel(&sensor);
  assert(!sensor.phase && !bus.head);
  return 0;
}
