#include <assert.h>
#include <stdint.h>
#include <string.h>

static uint32_t now;
static unsigned clock_reads, calls, aborts;
#define SPI_CONF_NOW() (++clock_reads, now)
#include <mod/spi.h>

PROCESS_INSTANCE(spi, worker);
static const spi_device_t chip = {100000, 8, 1, true};
static const uint8_t globe[] = {0xf0, 0x9f, 0x8c, 0x8d};
static bool selected, pending;
static unsigned pos;

static uint8_t device(void *ctx, const spi_device_t *cfg, uint8_t op,
                      uint8_t out, uint8_t *in)
{
  assert(ctx == &worker && cfg == &chip);
  ++calls;
  switch (op) {
    case SPI_SELECT:
      assert(!selected && !pending);
      selected = true;
      pos = 0;
      return ERR_SUCCESS;
    case SPI_EXCHANGE:
      assert(selected && !pending && out == 0xff);
      pending = true;
      return ERR_YIELDING;
    case SPI_POLL:
      assert(selected && pending && pos < sizeof(globe));
      *in = globe[pos++];
      pending = false;
      return ERR_SUCCESS;
    case SPI_RELEASE:
      assert(selected && !pending && pos == sizeof(globe));
      selected = false;
      return ERR_SUCCESS;
    case SPI_ABORT:
      assert(selected);
      ++aborts;
      selected = pending = false;
      return ERR_SUCCESS;
    default: return ERR_BUS_ERROR;
  }
}

static void attach(void)
{
  assert(process_new(&process_type_spi, &worker));
  assert(!worker.bus.head && !worker.bus.tail && !worker.bus.driver);
  worker.bus.driver = device;
  worker.bus.context = &worker;
  process_run();
  assert(process_is_idle());
}

static void submit(spi_request_t *r, uint8_t *bytes)
{
  r->device = &chip;
  r->rx = bytes;
  r->length = sizeof(globe);
  r->fill = 0xff;
  r->timeout = 12;
  assert(!spi_submit(&worker.bus, r));
}

static void ticks(unsigned n)
{
  while (n--) {
    unsigned before = calls;
    ++now;
    assert(process_post(NULL, EVENT_INTERVAL, NULL));
    process_run();
    assert(calls - before <= 1 && process_is_idle());
  }
}

#if PROCESS_CONF_PIPELINES
PROCESS_DEFINE(client, "client", 3,
  spi_request_t request;
  uint8_t bytes[sizeof(globe)], sent;
);
PROCESS_INSTANCE(client, source);

PROCESS_THREAD(client, ev, data)
{
  process_client_t *self = PROCESS_SELF(client);
  PROCESS_BEGIN();
  for (;;) {
    PROCESS_WAIT_EVENT_UNTIL(ev == EVENT_INTERVAL && !data);
    if (!self->request.status && self->sent < sizeof(globe) && pt_process->has_pipeout)
      self->sent += ipc_pipe_write(pt_process->pipeout, self->bytes + self->sent, 1);
  }
  PROCESS_FINALLY()
    spi_cancel(&self->request);
  PROCESS_END();
}

static void backpressure(void)
{
  static ipc_pipe_t pipe;
  static uint8_t ring[2];
  uint8_t byte = 0xaa;
  assert(!ipc_pipe_init(&pipe, ring, sizeof(ring), NULL, NULL));
  assert(ipc_pipe_write(&pipe, &byte, 1));
  assert(process_new(&process_type_client, &source));
  assert(process_connect_pipe(&source.base, &pipe));
  process_run();
  spi_request_t peer = {0};
  uint8_t response[sizeof(globe)];
  submit(&source.request, source.bytes);
  submit(&peer, response);
  ticks(2);
  assert(pending && process_pause(&source.base));
  ticks(8);
  assert(!source.request.status && !selected && worker.bus.head == &peer);
  assert(process_resume(&source.base));
  process_run();
  ticks(10);
  assert(!peer.status && !memcmp(response, globe, sizeof(globe)));
  assert(!source.sent && !worker.bus.head && !selected);
  assert(ipc_pipe_read(&pipe, &byte, 1) == 1 && byte == 0xaa);
  for (unsigned i = 0; i < sizeof(globe); ++i) {
    ticks(1);
    assert(ipc_pipe_read(&pipe, &byte, 1) == 1 && byte == globe[i]);
  }

  /* Destroy a client in the middle of its second byte. Its storage
   * can be reused immediately while the other client finishes. */
  submit(&source.request, source.bytes);
  submit(&peer, response);
  ticks(4);
  assert(pending && pos == 1);
  process_destroy(&source.base);
  process_run();
  assert(!selected && !pending && source.request.status == ERR_PROC_CANCELLED);
  assert(source.base.state == PROCESS_STATE_NONE && worker.bus.head == &peer);
  memset(source.bytes, 0, sizeof(globe));
  ticks(10);
  assert(!peer.status && !memcmp(response, globe, sizeof(globe)));
  for (unsigned i = 0; i < sizeof(globe); ++i) assert(!source.bytes[i]);
}
#endif

int main(void)
{
  process_init(NULL);
  attach();
  ticks(1);
  assert(!clock_reads && !calls);
  spi_request_t requests[4] = {0};
  uint8_t bytes[4][sizeof(globe)];
  for (unsigned i = 0; i < 4; ++i) submit(&requests[i], bytes[i]);
  process_poll(&worker.base);
  assert(process_post(NULL, EVENT_INTERVAL, &worker));
  process_run();
  assert(!clock_reads && !calls);
  ticks(2);
  assert(clock_reads == 2 && pending && process_pause(&worker.base));
  process_destroy(&worker.base);
  process_run();
  assert(aborts == 1 && !selected && !pending && !worker.bus.driver);
  assert(requests[0].status == ERR_PROC_CANCELLED && worker.bus.head == &requests[1]);
  assert(spi_submit(&worker.bus, &requests[0]) == ERR_ARG_INVALID);
  spi_cancel(&requests[2]);
  process_run();
  assert(worker.bus.head == &requests[3] && worker.base.state == PROCESS_STATE_EXITING);
  process_run();
  assert(worker.base.state == PROCESS_STATE_NONE && process_is_idle());
  for (unsigned i = 0; i < 4; ++i)
    assert(!requests[i].bus && requests[i].status == ERR_PROC_CANCELLED);

  attach();
  submit(&requests[0], bytes[0]);
  ticks(2);
  assert(pending && process_pause(&worker.base));
  now += requests[0].timeout;
  ticks(1);
  assert(process_resume(&worker.base));
  process_run();
  assert(requests[0].status == ERR_YIELDING);
  ticks(1);
  assert(requests[0].status == ERR_BUS_TIMEOUT && aborts == 2 && !selected);
#if PROCESS_CONF_PIPELINES
  backpressure();
  assert(aborts == 3);
#endif
  return 0;
}
