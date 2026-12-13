/* Two processes and 64 broadcasts at 1 ms. Mode 0 leaves the device
 * disabled. Mode 1 waits inline for a simulated 1500 us read. Mode 2
 * reads the same byte through a write / repeated START / read request. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>

static uint8_t sample, value;
static bool waiting, ok;
static uint32_t due, total, longest;

#if I2C_BENCH_MODE
static uint32_t started;

static void begin_read()
{
  started = micros();
  waiting = true;
}

static bool ready()
{
  if ((uint32_t)(micros() - started) < 1500) return false;
  waiting = false;
  return true;
}
#endif

#if I2C_BENCH_MODE == 2
#include <mod/i2c.h>
PROCESS_INSTANCE(i2c, worker);
static i2c_request_t request;
static const uint8_t reg = 3;

static uint8_t device(void *, uint8_t op, uint8_t out, uint8_t *in)
{
  switch (op) {
    case I2C_START_WRITE:
    case I2C_RESTART_READ: return out == 0x48 ? ERR_SUCCESS : ERR_BUS_NACK;
    case I2C_WRITE: return out == reg ? ERR_SUCCESS : ERR_BUS_ERROR;
    case I2C_READ_NACK:
      begin_read();
      return ERR_YIELDING;
    case I2C_POLL:
      if (!ready()) return ERR_YIELDING;
      *in = 42;
      return ERR_SUCCESS;
    case I2C_STOP: return ERR_SUCCESS;
    default: return ERR_BUS_ERROR;
  }
}
#else
PROCESS_DEFINE(i2c, "i2c", 3, );
PROCESS_INSTANCE(i2c, worker);
PROCESS_THREAD(i2c, ev, data)
{
  PROCESS_BEGIN();
  for (;;) {
    PROCESS_WAIT_EVENT_UNTIL(ev == EVENT_INTERVAL && !data);
#if I2C_BENCH_MODE == 1
    if (!(sample & 7)) {
      begin_read();
      while (!ready()) {}
      value = 42;
    }
#endif
  }
  PROCESS_FINALLY()
  PROCESS_END();
}
#endif

PROCESS_DEFINE(observer, "observer", 3, uint8_t ticks, during;);
PROCESS_INSTANCE(observer, peer);
PROCESS_THREAD(observer, ev, data)
{
  (void)data;
  if (ev == EVENT_INTERVAL) {
    ++PROCESS_SELF(observer)->ticks;
    if (waiting) ++PROCESS_SELF(observer)->during;
  }
  return PT_WAITING;
}

static void send(const char *s)
{
  while (*s) {
    while (!uart0_tx_is_available()) {}
    uart0_tx_write8(*s++);
  }
}

static void number(uint32_t n)
{
  char buf[11], *p = buf + sizeof(buf);
  *--p = 0;
  do {
    *--p = '0' + n % 10;
    n /= 10;
  } while (n);
  send(" ");
  send(p);
}

void setup()
{
  process_init(NULL);
  uart0_open(UART_BAUD_9600);
  ok = process_new(&process_type_i2c, &worker) != NULL;
  ok &= process_new(&process_type_observer, &peer) != NULL;
#if I2C_BENCH_MODE == 2
  worker.bus.driver = device;
  request.address = 0x48;
  request.tx = &reg;
  request.tx_len = 1;
  request.rx = &value;
  request.rx_len = 1;
  request.timeout = 10000;
#endif
  process_run();
  due = micros();
}

void loop()
{
  if (sample >= 64 || (int32_t)(micros() - due) < 0) return;
  due += 1000;
  if (!(sample & 7)) {
    value = 0;
#if I2C_BENCH_MODE == 2
    ok &= i2c_submit(&worker.bus, &request) == ERR_SUCCESS;
#endif
  }
  ok &= process_post(NULL, EVENT_INTERVAL, NULL) != 0;
  uint32_t start = micros();
  process_run();
  uint32_t elapsed = micros() - start;
  total += elapsed;
  if (elapsed > longest) longest = elapsed;
  ++sample;
  ok &= process_is_idle() && peer.ticks == sample;
  if (!(sample & 7)) {
    ok &= value == (I2C_BENCH_MODE ? 42 : 0);
#if I2C_BENCH_MODE == 2
    ok &= request.status == ERR_SUCCESS && !worker.bus.head;
#endif
  }
  if (sample == 64) {
    send("us 64 turns, max, ticks during read, worker/request B");
    number(total);
    number(longest);
    number(peer.during);
    number(sizeof(worker));
#if I2C_BENCH_MODE == 2
    number(sizeof(request));
    ok &= peer.during == 16;
#else
    number(0);
    ok &= peer.during == 0;
#endif
    ok &= I2C_BENCH_MODE == 1 ? longest >= 1500 : longest < 1000;
    send(ok ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
  }
}
