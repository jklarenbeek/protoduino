/* Two processes and 64 broadcasts at 1 ms. Mode 0 leaves the device
 * disabled. Mode 1 waits inline for a simulated 1500 us transfer. Mode 2
 * exchanges the same byte while a second process observes its progress. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>

#ifndef SPI_BENCH_MODE
#define SPI_BENCH_MODE 2
#endif

static uint8_t sample, value;
static bool waiting, ok;
static uint32_t due, total, longest;

#if SPI_BENCH_MODE
static uint32_t started;

static void begin_exchange()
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

#if SPI_BENCH_MODE == 2
#include <mod/spi.h>
PROCESS_INSTANCE(spi, worker);
static spi_request_t request;
static const spi_device_t chip = {1000000, 7, 0, false};
static const uint8_t command = 0xd5;

static uint8_t device(void *, const spi_device_t *cfg, uint8_t op, uint8_t out, uint8_t *in)
{
  if (cfg != &chip) return ERR_BUS_ERROR;
  switch (op) {
    case SPI_SELECT: return ERR_SUCCESS;
    case SPI_EXCHANGE:
      if (out != command || waiting) return ERR_BUS_ERROR;
      begin_exchange();
      return ERR_YIELDING;
    case SPI_POLL:
      if (!waiting) return ERR_BUS_ERROR;
      if (!ready()) return ERR_YIELDING;
      *in = 42;
      return ERR_SUCCESS;
    case SPI_RELEASE: return ERR_SUCCESS;
    case SPI_ABORT: waiting = false; return ERR_SUCCESS;
    default: return ERR_BUS_ERROR;
  }
}
#else
PROCESS_DEFINE(spi, "spi", 3, );
PROCESS_INSTANCE(spi, worker);
PROCESS_THREAD(spi, ev, data)
{
  PROCESS_BEGIN();
  for (;;) {
    PROCESS_WAIT_EVENT_UNTIL(ev == EVENT_INTERVAL && !data);
#if SPI_BENCH_MODE == 1
    if (!(sample & 7)) {
      begin_exchange();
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
  ok = process_new(&process_type_spi, &worker) != NULL;
  ok &= process_new(&process_type_observer, &peer) != NULL;
#if SPI_BENCH_MODE == 2
  worker.bus.driver = device;
  request.device = &chip;
  request.tx = &command;
  request.rx = &value;
  request.length = 1;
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
#if SPI_BENCH_MODE == 2
    ok &= spi_submit(&worker.bus, &request) == ERR_SUCCESS;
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
    ok &= value == (SPI_BENCH_MODE ? 42 : 0);
#if SPI_BENCH_MODE == 2
    ok &= request.status == ERR_SUCCESS && !worker.bus.head;
#endif
  }
  if (sample == 64) {
    send("us 64 turns, max, ticks during exchange, worker/request B");
    number(total);
    number(longest);
    number(peer.during);
    number(sizeof(worker));
#if SPI_BENCH_MODE == 2
    number(sizeof(request));
    ok &= peer.during == 16;
#else
    number(0);
    ok &= peer.during == 0;
#endif
    ok &= SPI_BENCH_MODE == 1 ? longest >= 1500 : longest < 1000;
    send(ok ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
  }
}
