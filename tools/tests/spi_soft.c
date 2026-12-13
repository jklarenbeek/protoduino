#include <assert.h>
#include <lib/bus/spi_soft.h>

enum { CS, CLOCK, MOSI, MISO };
static spi_bus_t bus;
static spi_request_t r;
static spi_soft_t pins;
static spi_device_t cfg = {120000, CS, 0, false};
static const uint8_t tx[] = {0x96, 0x7d}, rx[] = {0x81, 0x2a};
static uint8_t buffer[2];
static bool active, clk, data;
static uint32_t now;
static unsigned edges, reads, writes;

static uint32_t time_us(void) { return now; }

static bool bit(const uint8_t *bytes, unsigned index)
{
  assert(index < 16);
  unsigned shift = cfg.lsb_first ? index % 8 : 7 - index % 8;
  return ((bytes[index / 8] >> shift) & 1) != 0;
}

static void set_pin(uint8_t pin, bool level)
{
  ++writes;
  if (pin == CS) {
    assert(level == active);
    active = !level;
    if (active) assert(clk == (cfg.mode >= 2));
  } else if (pin == CLOCK) {
    if (active) {
      assert(level != clk);
      ++edges;
    }
    clk = level;
  } else {
    assert(pin == MOSI && active);
    assert(clk == (cfg.mode == 1 || cfg.mode == 2));
    data = level;
  }
}

static bool get_pin(uint8_t pin)
{
  assert(active && pin == MISO && edges == 2 * reads + 1 + (cfg.mode & 1));
  assert(clk == (cfg.mode == 0 || cfg.mode == 3));
  assert(data == bit(tx, reads));
  return bit(rx, reads++);
}

static void begin(void)
{
  now = UINT32_MAX - 2;
  reads = edges = 0;
  buffer[0] = tx[0];
  buffer[1] = tx[1];
  assert(!spi_submit(&bus, &r));
  spi_step(&bus, now);
  assert(active && !edges);
  spi_step(&bus, now);
}

static void transfer(void)
{
  begin();
  for (unsigned i = 0; i < 32; ++i) {
    /* 120 kHz rounds up to 5 us per half period. Start across wrap,
     * then delay one edge. No catch-up transitions are allowed. */
    unsigned before = writes;
    now += 4;
    spi_step(&bus, now);
    assert(active && writes == before && edges == i);
    now += i == 3 ? 100 : 1;
    spi_step(&bus, now);
    assert(active && edges == i + 1);
    if (i == 15) {
      assert(buffer[0] == rx[0] && buffer[1] == tx[1]);
      spi_step(&bus, now);
    }
  }
  assert(reads == 16 && buffer[1] == rx[1] && clk == (cfg.mode >= 2));
  now += 4;
  spi_step(&bus, now);
  assert(active && r.status == ERR_YIELDING);
  ++now;
  spi_step(&bus, now);
  assert(!active && !r.status && !r.bus);
}

int main(void)
{
  bus.driver = spi_soft_driver;
  bus.context = &pins;
  pins.write = set_pin;
  pins.read = get_pin;
  pins.time_us = time_us;
  pins.sck = CLOCK;
  pins.mosi = MOSI;
  pins.miso = MISO;
  r.device = &cfg;
  r.tx = r.rx = buffer;
  r.length = sizeof(buffer);
  r.timeout = 1000;

  cfg.cs = CLOCK;
  assert(!spi_submit(&bus, &r));
  spi_step(&bus, now);
  assert(r.status == ERR_ARG_INVALID && !writes);
  cfg.cs = CS;
  for (cfg.mode = 0; cfg.mode < 4; ++cfg.mode) {
    cfg.lsb_first = false;
    transfer();
    cfg.lsb_first = true;
    begin();
    now += 5;
    spi_step(&bus, now);
    assert(edges == 1 && active);
    spi_cancel(&r);
    assert(!active && clk == (cfg.mode >= 2) && edges == 1);
    assert(r.status == ERR_PROC_CANCELLED && buffer[0] == tx[0]);
    transfer();
  }
  return 0;
}
