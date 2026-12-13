#include <assert.h>
#include <stdint.h>
#include <string.h>

static uint32_t now;
static unsigned clock_reads, calls, aborts;
#define I2C_CONF_NOW() (++clock_reads, now)
#include <mod/i2c.h>

PROCESS_INSTANCE(i2c, worker);
static const uint8_t globe[] = {0xf0, 0x9f, 0x8c, 0x8d};
static uint8_t index_in_reply;

static uint8_t device(void *context, uint8_t op, uint8_t out, uint8_t *in)
{
  assert(context == &index_in_reply);
  ++calls;
  switch (op) {
    case I2C_START_READ:
      index_in_reply = 0;
      return out == 0x48 ? ERR_SUCCESS : ERR_BUS_NACK;
    case I2C_READ_ACK:
    case I2C_READ_NACK:
      assert(index_in_reply < sizeof(globe));
      *in = globe[index_in_reply++];
      return ERR_SUCCESS;
    case I2C_ABORT: ++aborts; return ERR_SUCCESS;
    case I2C_STOP: return ERR_SUCCESS;
    default: return ERR_BUS_ERROR;
  }
}

static void attach(void)
{
  assert(process_new(&process_type_i2c, &worker));
  assert(!worker.bus.head && !worker.bus.tail && !worker.bus.driver);
  worker.bus.driver = device;
  worker.bus.context = &index_in_reply;
  process_run();
  assert(process_is_idle());
}

static void submit(i2c_request_t *r, uint8_t *bytes)
{
  r->address = 0x48;
  r->rx = bytes;
  r->rx_len = sizeof(globe);
  r->timeout = 10;
  assert(i2c_submit(&worker.bus, r) == ERR_SUCCESS);
}

static void tick(void)
{
  unsigned before = calls;
  ++now;
  assert(process_post(NULL, EVENT_INTERVAL, NULL));
  process_run();
  assert(calls - before <= 1 && process_is_idle());
}

#if PROCESS_CONF_PIPELINES
PROCESS_DEFINE(client, "client", 3,
  i2c_request_t request;
  uint8_t bytes[sizeof(globe)], sent;
);
PROCESS_INSTANCE(client, source);

PROCESS_THREAD(client, ev, data)
{
  process_client_t *self = PROCESS_SELF(client);
  PROCESS_BEGIN();
  for (;;) {
    PROCESS_WAIT_EVENT_UNTIL(ev == EVENT_INTERVAL && !data);
    if (self->request.status == ERR_SUCCESS && self->sent < sizeof(globe) &&
        pt_process->has_pipeout)
      self->sent += ipc_pipe_write(pt_process->pipeout, self->bytes + self->sent, 1);
  }
  PROCESS_FINALLY()
    i2c_cancel(&self->request);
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
  submit(&source.request, source.bytes);
  i2c_request_t peer = {0};
  uint8_t response[sizeof(globe)];
  submit(&peer, response);
  tick();
  assert(process_pause(&source.base));
  for (unsigned i = 0; i < 5; ++i) tick();
  assert(source.request.status == ERR_SUCCESS && worker.bus.head == &peer);
  assert(process_resume(&source.base));
  process_run();
  for (unsigned i = 0; i < 6; ++i) tick();
  assert(peer.status == ERR_SUCCESS && !memcmp(response, globe, sizeof(globe)));
  assert(!source.sent && !worker.bus.head && !aborts);
  assert(ipc_pipe_read(&pipe, &byte, 1) == 1 && byte == 0xaa);
  for (unsigned i = 0; i < sizeof(globe); ++i) {
    tick();
    assert(ipc_pipe_read(&pipe, &byte, 1) == 1 && byte == globe[i]);
  }
  /* The client exits with a partially filled buffer. Its successor can
   * finish while the same process storage is used for something else. */
  submit(&source.request, source.bytes);
  submit(&peer, response);
  tick();
  tick();
  process_destroy(&source.base);
  process_run();
  assert(aborts == 1 && source.request.status == ERR_PROC_CANCELLED);
  assert(source.base.state == PROCESS_STATE_NONE && worker.bus.head == &peer);
  memset(source.bytes, 0, sizeof(globe));
  for (unsigned i = 0; i < 6; ++i) tick();
  assert(peer.status == ERR_SUCCESS && !memcmp(response, globe, sizeof(globe)));
  for (unsigned i = 0; i < sizeof(globe); ++i) assert(!source.bytes[i]);
}
#endif

static void cleanup(void)
{
  i2c_request_t requests[4] = {0};
  uint8_t bytes[4][sizeof(globe)];
  for (unsigned i = 0; i < 4; ++i) submit(&requests[i], bytes[i]);
  unsigned before = aborts;
  tick();
  assert(process_pause(&worker.base));
  process_destroy(&worker.base);
  process_run();
  assert(aborts == before + 1 && requests[0].status == ERR_PROC_CANCELLED);
  assert(!worker.bus.driver && worker.bus.head == &requests[1]);
  assert(i2c_submit(&worker.bus, &requests[0]) == ERR_ARG_INVALID);
  i2c_cancel(&requests[2]);
  process_run();
  assert(worker.bus.head == &requests[3] && worker.base.state == PROCESS_STATE_EXITING);
  process_run();
  assert(worker.base.state == PROCESS_STATE_NONE && process_is_idle());
  for (unsigned i = 0; i < 4; ++i)
    assert(!requests[i].bus && requests[i].status == ERR_PROC_CANCELLED);
  assert(aborts == before + 1);

  attach();
  submit(&requests[0], bytes[0]);
  tick();
  assert(process_pause(&worker.base));
  now += requests[0].timeout;
  tick();
  assert(process_resume(&worker.base));
  process_run();
  assert(requests[0].status == ERR_YIELDING);
  tick();
  assert(requests[0].status == ERR_BUS_TIMEOUT && aborts == before + 2);
}

int main(void)
{
  process_init(NULL);
  attach();
  tick();
  assert(!clock_reads && !calls);
  i2c_request_t r = {0};
  uint8_t bytes[sizeof(globe)];
  r.address = 0x49;
  r.rx = bytes;
  r.rx_len = sizeof(bytes);
  r.timeout = 10;
  assert(i2c_submit(&worker.bus, &r) == ERR_SUCCESS);
  process_poll(&worker.base);
  assert(process_post(NULL, EVENT_INTERVAL, &worker));
  process_run();
  assert(!clock_reads && !calls);
  tick();
  tick();
  assert(r.status == ERR_BUS_NACK && calls == 2 && clock_reads == 2);
#if PROCESS_CONF_PIPELINES
  backpressure();
#endif
  cleanup();
  return 0;
}
