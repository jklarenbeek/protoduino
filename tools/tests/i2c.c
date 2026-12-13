#include <assert.h>
#include <string.h>
#include <lib/bus/i2c.h>

/* A command can take several steps. Reissuing it would write twice. */
typedef struct {
  uint8_t ops[520], pending, delay, polls, fail_op, error;
  unsigned count, calls, writes, reads;
} fake_t;

static uint8_t drive(void *context, uint8_t op, uint8_t out, uint8_t *in)
{
  fake_t *f = (fake_t *)context;
  ++f->calls;
  if (op == I2C_POLL) {
    assert(f->pending && f->polls);
    if (--f->polls) return ERR_YIELDING;
    op = f->pending;
    f->pending = 0;
  } else {
    assert(f->count < sizeof(f->ops));
    f->ops[f->count++] = op;
    if (op == I2C_ABORT) {
      f->pending = 0;
      return ERR_SUCCESS;
    }
    assert(!f->pending);
    if (op == I2C_WRITE) assert(out == (uint8_t)f->writes++);
    if (op == I2C_START_WRITE || op == I2C_START_READ || op == I2C_RESTART_READ)
      assert(out == 0x48);
    if (f->delay) {
      f->pending = op;
      f->polls = f->delay;
      return ERR_YIELDING;
    }
  }
  if (op == f->fail_op) return f->error;
  if (op == I2C_READ_ACK || op == I2C_READ_NACK) {
    assert(in);
    *in = (uint8_t)++f->reads;
  } else assert(!in);
  return ERR_SUCCESS;
}

static i2c_request_t request(uint8_t *data, uint8_t tx_len, uint8_t rx_len)
{
  i2c_request_t r;
  memset(&r, 0, sizeof(r));
  r.address = 0x48;
  r.timeout = 2000;
  r.tx = tx_len ? data : NULL;
  r.rx = rx_len ? data : NULL;
  r.tx_len = tx_len;
  r.rx_len = rx_len;
  return r;
}

static void attach(i2c_bus_t *bus, fake_t *f)
{
  memset(bus, 0, sizeof(*bus));
  memset(f, 0, sizeof(*f));
  bus->driver = drive;
  bus->context = f;
}

static void drain(i2c_bus_t *bus)
{
  fake_t *f = (fake_t *)bus->context;
  for (unsigned i = 0; bus->head; ++i) {
    assert(i < 2000);
    unsigned calls = f->calls;
    i2c_step(bus, i);
    assert(f->calls == calls + 1);
  }
  assert(!bus->tail && !bus->phase && !f->pending);
  unsigned calls = f->calls;
  i2c_step(bus, 0);
  assert(f->calls == calls);
}

static void transfer(uint8_t tx, uint8_t rx, uint8_t delay)
{
  fake_t f;
  i2c_bus_t bus;
  attach(&bus, &f);
  f.delay = delay;
  uint8_t bytes[257];
  for (unsigned i = 0; i < sizeof(bytes); ++i) bytes[i] = (uint8_t)(i - 1);
  /* The read can reuse the write buffer after the repeated START. */
  i2c_request_t r = request(bytes + 1, tx, rx);
  assert(i2c_submit(&bus, &r) == ERR_SUCCESS);
  drain(&bus);
  assert(!r.bus && r.status == ERR_SUCCESS && f.writes == tx && f.reads == rx);
  assert(f.calls == f.count * (delay + 1));
  unsigned n = 0;
  if (tx) {
    assert(f.ops[n++] == I2C_START_WRITE);
    for (unsigned i = 0; i < tx; ++i) assert(f.ops[n++] == I2C_WRITE);
  }
  if (rx) {
    assert(f.ops[n++] == (tx ? I2C_RESTART_READ : I2C_START_READ));
    for (unsigned i = 1; i < rx; ++i) assert(f.ops[n++] == I2C_READ_ACK);
    assert(f.ops[n++] == I2C_READ_NACK);
  }
  assert(f.ops[n++] == I2C_STOP && f.count == n);
  for (unsigned i = 0; i < sizeof(bytes); ++i)
    assert(bytes[i] == (uint8_t)((i && i <= rx) ? i : i - 1));
}

static void failure(uint8_t op, uint8_t error)
{
  fake_t f;
  i2c_bus_t bus;
  attach(&bus, &f);
  f.delay = 1;
  f.fail_op = op;
  f.error = error;
  uint8_t bytes[2] = {0, 0};
  i2c_request_t r = request(bytes, 1, 2);
  assert(i2c_submit(&bus, &r) == ERR_SUCCESS);
  drain(&bus);
  assert(r.status == error && !r.bus);
  if (error == ERR_BUS_NACK && op != I2C_STOP) {
    assert(f.ops[f.count - 2] == op && f.ops[f.count - 1] == I2C_STOP);
  } else assert(f.ops[f.count - 1] == op);
  /* Reuse the same descriptor immediately after the failure. */
  f.fail_op = 0;
  f.reads = 0;
  r.tx_len = 0;
  assert(i2c_submit(&bus, &r) == ERR_SUCCESS);
  drain(&bus);
  assert(r.status == ERR_SUCCESS && bytes[0] == 1 && bytes[1] == 2);
}

static void contention(void)
{
  i2c_bus_t bus, other;
  fake_t f, second;
  attach(&bus, &f);
  attach(&other, &second);
  uint8_t bytes[4] = {0};
  i2c_request_t a = request(bytes, 0, 1), b = request(bytes + 1, 0, 1);
  i2c_request_t c = request(bytes + 2, 0, 1), d = request(bytes + 3, 0, 1);
  assert(!i2c_submit(&bus, &a) && !i2c_submit(&bus, &b) && !i2c_submit(&bus, &c));
  assert(i2c_submit(&other, &b) == ERR_IO_BUSY && !other.head);
  i2c_cancel(&a); /* Head, before first service. */
  assert(!f.calls && a.status == ERR_PROC_CANCELLED && bus.head == &b);
  assert(!i2c_submit(&bus, &a) && !i2c_submit(&other, &d));
  f.delay = 2;
  i2c_step(&bus, 0);
  i2c_cancel(&c);
  i2c_cancel(&a);
  assert(f.calls == 1 && bus.tail == &b && !b.next && !b.prev);
  assert(!i2c_submit(&bus, &a) && !i2c_submit(&bus, &c));
  drain(&other);
  assert(bytes[3] == 1 && !bytes[1] && b.status == ERR_YIELDING);
  i2c_cancel(&b);
  i2c_cancel(&b);
  assert(f.calls == 2 && f.ops[1] == I2C_ABORT && b.status == ERR_PROC_CANCELLED);
  assert(!i2c_submit(&bus, &b));
  drain(&bus);
  assert(bytes[0] == 1 && bytes[2] == 2 && bytes[1] == 3);
}

static void timeout(void)
{
  i2c_bus_t bus;
  fake_t f;
  attach(&bus, &f);
  uint8_t byte = 0xaa;
  i2c_request_t a = request(&byte, 0, 1), b = request(&byte, 0, 1);
  a.timeout = 5;
  b.timeout = 3;
  assert(!i2c_submit(&bus, &a) && !i2c_submit(&bus, &b));
  i2c_step(&bus, UINT32_MAX - 2);
  f.delay = 8;
  i2c_step(&bus, UINT32_MAX);
  i2c_step(&bus, 1);
  assert(a.status == ERR_YIELDING && f.pending == I2C_READ_NACK);
  i2c_step(&bus, 2);
  assert(a.status == ERR_BUS_TIMEOUT && f.ops[2] == I2C_ABORT && byte == 0xaa);
  assert(f.calls == 4 && bus.head == &b);
  f.delay = 0;
  for (uint32_t t = 20; t < 23; ++t) i2c_step(&bus, t);
  assert(b.status == ERR_SUCCESS && !bus.head && byte == 1);
}

static void invalid(void)
{
  i2c_bus_t bus;
  fake_t f;
  attach(&bus, &f);
  uint8_t byte = 0;
  i2c_request_t r = request(&byte, 1, 1);
  assert(i2c_submit(NULL, &r) == ERR_ARG_INVALID);
  assert(i2c_submit(&bus, NULL) == ERR_ARG_INVALID);
  r.address = 128;
  assert(i2c_submit(&bus, &r) == ERR_ARG_INVALID);
  r.address = 1;
  r.timeout = 0;
  assert(i2c_submit(&bus, &r) == ERR_ARG_INVALID);
  r.timeout = 1;
  r.rx = NULL;
  assert(i2c_submit(&bus, &r) == ERR_ARG_INVALID);
  r.rx_len = 0;
  r.tx = NULL;
  assert(i2c_submit(&bus, &r) == ERR_ARG_INVALID);
  r.tx_len = 0;
  assert(i2c_submit(&bus, &r) == ERR_ARG_INVALID);
  assert(!f.calls && !bus.head && !bus.tail && !r.bus);
}

int main(void)
{
  const uint8_t lengths[] = {0, 1, 2, 255};
  for (unsigned i = 0; i < sizeof(lengths); ++i)
    for (unsigned j = 0; j < sizeof(lengths); ++j)
      if (i || j)
        for (uint8_t delay = 0; delay <= 2; ++delay)
          transfer(lengths[i], lengths[j], delay);
  failure(I2C_START_WRITE, ERR_BUS_NACK);
  failure(I2C_WRITE, ERR_BUS_NACK);
  failure(I2C_RESTART_READ, ERR_BUS_NACK);
  failure(I2C_START_WRITE, ERR_BUS_ARBITRATION);
  failure(I2C_READ_NACK, ERR_BUS_ERROR);
  failure(I2C_STOP, ERR_BUS_ERROR);
  contention();
  timeout();
  invalid();
  return 0;
}
