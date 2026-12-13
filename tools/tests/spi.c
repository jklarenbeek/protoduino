#include <assert.h>
#include <string.h>
#include <lib/bus/spi.h>

static const spi_device_t fast = {8000000, 7, 0, false};
static const spi_device_t slow = {125000, 2, 3, true};
static spi_bus_t bus;
static spi_request_t a, b, c, d;
static uint8_t bytes[UINT16_MAX], reply[UINT16_MAX];

static struct {
  const spi_device_t *selected;
  unsigned calls, issued, released, aborted;
  uint8_t delay, remaining, pending, fail, sent;
} fake;

static uint8_t controller(void *ctx, const spi_device_t *device, uint8_t op,
                          uint8_t out, uint8_t *in)
{
  assert(ctx == &fake && (device == &fast || device == &slow));
  ++fake.calls;
  if (op == SPI_ABORT) {
    assert(!in && fake.selected == device);
    fake.selected = NULL;
    fake.pending = 0;
    ++fake.aborted;
    return ERR_SUCCESS;
  }
  if (op == SPI_POLL) {
    assert(fake.pending && fake.remaining && fake.selected == device);
    --fake.remaining;
  } else {
    assert(!fake.pending);
    if (op == SPI_SELECT) {
      assert(!fake.selected);
      fake.selected = device;
    } else {
      assert(device == fake.selected);
      if (op == SPI_EXCHANGE) {
        ++fake.issued;
        fake.sent = out;
      }
    }
    fake.pending = op;
    fake.remaining = fake.delay;
  }
  op = fake.pending;
  assert((in != NULL) == (op == SPI_EXCHANGE));
  if (fake.remaining) return ERR_YIELDING;
  fake.pending = 0;
  if (op == fake.fail) {
    if (op == SPI_SELECT) fake.selected = NULL;
    return ERR_BUS_ERROR;
  }
  if (op == SPI_EXCHANGE) *in = (uint8_t)(fake.sent ^ device->cs);
  else if (op == SPI_RELEASE) {
    fake.selected = NULL;
    ++fake.released;
  } else assert(op == SPI_SELECT);
  return ERR_SUCCESS;
}

static void prepare(spi_request_t *r, const spi_device_t *device)
{
  memset(r, 0, sizeof(*r));
  r->device = device;
  r->length = 1;
  r->timeout = 1000000;
  r->tx = bytes;
  r->rx = reply;
  r->fill = 0xa5;
}

static void step(uint32_t now)
{
  unsigned before = fake.calls;
  spi_step(&bus, now);
  assert(fake.calls == before + 1);
}

static void invalid(void)
{
  spi_device_t cfg = fast;
  prepare(&a, NULL);
  a.status = ERR_PROC_CANCELLED;
  assert(spi_submit(NULL, &a) == ERR_ARG_INVALID);
  assert(spi_submit(&bus, NULL) == ERR_ARG_INVALID);
  assert(spi_submit(&bus, &a) == ERR_ARG_INVALID);
  a.device = &cfg;
  cfg.mode = 4;
  assert(spi_submit(&bus, &a) == ERR_ARG_INVALID);
  cfg.mode = 2;
  cfg.hz = 0;
  assert(spi_submit(&bus, &a) == ERR_ARG_INVALID);
  a.device = &fast;
  a.timeout = 0;
  assert(spi_submit(&bus, &a) == ERR_ARG_INVALID);
  a.timeout = 5;
  a.length = 0;
  assert(spi_submit(&bus, &a) == ERR_ARG_INVALID);
  a.length = 1;
  a.tx = a.rx = NULL;
  assert(spi_submit(&bus, &a) == ERR_ARG_INVALID);
  assert(!a.bus && a.status == ERR_PROC_CANCELLED && !bus.head && !bus.tail);
  spi_cancel(NULL);
  spi_step(&bus, 0);
  assert(!fake.calls);
}

static void transfers(void)
{
  static const uint16_t lengths[] = {1, 2, 255, 256, 512, UINT16_MAX};
  for (unsigned n = 0; n < sizeof(lengths) / sizeof(*lengths); ++n) {
    for (unsigned kind = 0; kind < 4; ++kind) {
      for (fake.delay = 0; fake.delay <= 2; ++fake.delay) {
        prepare(&a, kind & 1 ? &slow : &fast);
        a.length = lengths[n];
        if (kind == 1) a.rx = bytes;
        if (kind == 2) a.tx = NULL;
        if (kind == 3) a.rx = NULL;
        for (unsigned i = 0; i < a.length; ++i) bytes[i] = (uint8_t)i;
        memset(reply, 0xcc, a.length);
        unsigned issued = fake.issued, released = fake.released;
        assert(!spi_submit(&bus, &a));
        unsigned turns = (a.length + 2u) * (1u + fake.delay);
        for (unsigned t = 0; t < turns; ++t) {
          assert(a.bus == &bus && a.status == ERR_YIELDING);
          step(t);
        }
        assert(!a.bus && !a.status && !fake.selected && !bus.head && !bus.tail);
        assert(fake.issued == issued + a.length && fake.released == released + 1);
        for (unsigned i = 0; i < a.length; ++i) {
          uint8_t sent = a.tx ? (uint8_t)i : a.fill;
          if (a.rx) assert(a.rx[i] == (sent ^ a.device->cs));
          if (a.rx != bytes) assert(bytes[i] == (uint8_t)i);
          if (a.rx != reply) assert(reply[i] == 0xcc);
        }
      }
    }
  }
}

static void sharing(void)
{
  spi_bus_t other = bus;
  prepare(&a, &fast);
  prepare(&b, &slow);
  prepare(&c, &fast);
  prepare(&d, &slow);
  a.tx = a.rx = bytes;
  bytes[0] = 0x42;
  b.tx = NULL;
  b.timeout = 3;
  c.rx = d.rx = NULL;
  c.tx = d.tx = bytes + 1;
  fake.delay = 2;
  assert(!spi_submit(&bus, &a) && !spi_submit(&bus, &b));
  assert(!spi_submit(&bus, &c) && !spi_submit(&bus, &d));
  assert(spi_submit(&other, &b) == ERR_IO_BUSY && !other.head);
  step(0);
  assert(spi_submit(&bus, &a) == ERR_IO_BUSY);
  spi_cancel(&c);
  assert(b.next == &d && d.prev == &b);
  spi_cancel(&d);
  assert(bus.tail == &b && !b.next && b.prev == &a);
  assert(c.status == ERR_PROC_CANCELLED && d.status == ERR_PROC_CANCELLED);
  for (unsigned i = 1; i < 9; ++i) {
    assert(fake.selected == &fast && !fake.aborted);
    if (i <= 5) assert(bytes[0] == 0x42);
    step(i);
  }
  assert(!a.status && bytes[0] == (0x42 ^ fast.cs) && !fake.selected);
  assert(bus.head == &b && !b.prev && b.status == ERR_YIELDING);
  fake.delay = 0;
  step(UINT32_MAX);
  assert(fake.selected == &slow);
  step(0);
  assert(fake.sent == b.fill && reply[0] == (b.fill ^ slow.cs));
  step(1);
  spi_cancel(&b);
  assert(!b.status && !bus.head && !fake.selected && !fake.aborted);
}

static void interrupted(void)
{
  /* Before selection, during each pending phase and before release. */
  for (unsigned count = 0; count < 9; ++count) {
    prepare(&a, &fast);
    prepare(&b, &slow);
    b.tx = NULL;
    b.rx = reply + 1;
    fake.delay = 2;
    unsigned aborted = fake.aborted;
    assert(!spi_submit(&bus, &a) && !spi_submit(&bus, &b));
    for (unsigned i = 0; i < count; ++i) step(i);
    spi_cancel(&a);
    spi_cancel(&a);
    assert(a.status == ERR_PROC_CANCELLED && !a.bus && !a.next && !a.prev);
    assert(fake.aborted == aborted + (count != 0) && !fake.selected && !fake.pending);
    assert(bus.head == &b && bus.tail == &b);
    fake.delay = 0;
    for (unsigned i = 0; i < 3; ++i) step(i);
    assert(!b.status && !fake.selected);
  }

  prepare(&a, &slow);
  a.timeout = 5;
  fake.delay = 1;
  reply[0] = 0xcc;
  unsigned aborted = fake.aborted;
  assert(!spi_submit(&bus, &a));
  step(UINT32_MAX - 2);
  step(UINT32_MAX - 1);
  step(UINT32_MAX);
  step(2);
  assert(a.status == ERR_BUS_TIMEOUT && !a.bus && !fake.selected);
  assert(reply[0] == 0xcc && fake.aborted == aborted + 1);

  for (fake.fail = SPI_SELECT; fake.fail <= SPI_RELEASE; ++fake.fail) {
    aborted = fake.aborted;
    a.timeout = 10;
    assert(!spi_submit(&bus, &a));
    for (unsigned i = 0; i < 7 && a.bus; ++i) step(i);
    assert(!a.bus && a.status == ERR_BUS_ERROR && !fake.selected);
    assert(fake.aborted == aborted + (fake.fail != SPI_SELECT));
    if (fake.fail != SPI_RELEASE) assert(reply[0] == 0xcc);
  }
  fake.fail = 0;
  assert(!spi_submit(&bus, &a));
  for (unsigned i = 0; i < 6; ++i) step(i);
  assert(!a.status && !a.bus && !fake.selected);
}

int main(void)
{
  bus.driver = controller;
  bus.context = &fake;
  invalid();
  transfers();
  sharing();
  interrupted();
  return 0;
}
