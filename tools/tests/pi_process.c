/* Respect downstream backpressure and keep a partial turn cancellable. */
#include <assert.h>
#include <stdint.h>
static uint32_t sample_clock(void);
#define PI_CONF_NOW_MS() sample_clock()
#include <mod/pi.h>

PROCESS_INSTANCE(pi, stage);
static ipc_pipe_t output;
static uint8_t bytes[2];
static uint32_t now;
static unsigned reads, ticks;
static bool race;

static uint32_t sample_clock(void)
{
  ++reads;
  if (race) {
    /* Another writer took the last slot after the space check. */
    const uint8_t marker = 99;
    assert(ipc_pipe_write(&output, &marker, 1));
  }
  return now;
}

PROCESS(peer, "peer", 3);
PROCESS_THREAD(peer, ev, data)
{
  (void)pt_process;
  (void)data;
  if (ev == EVENT_INTERVAL) ++ticks;
  return PT_WAITING;
}

static void start(void)
{
  assert(process_new(&process_type_pi, &stage));
  const pi_config_t fan = {128, 32, 128, 0, 200, true};
  stage.config = fan;
  assert(process_connect_pipe(&stage.base, &output));
  process_run();
  assert(process_is_idle());
}

static void queue(uint8_t x)
{
  assert(ipc_pipe_write(stage.base.pipein, &x, 1));
}

static void expect(uint8_t command)
{
  uint8_t x;
  assert(ipc_pipe_read(&output, &x, 1) && x == command);
  assert(!ipc_pipe_available(&output));
}

static void tick(void)
{
  unsigned before = ticks;
  assert(process_post(NULL, EVENT_INTERVAL, NULL));
  process_run();
  assert(ticks == before + 1);
  assert(process_is_idle());
}

int main(void)
{
  process_init(NULL);
  assert(ipc_pipe_init(&output, bytes, sizeof(bytes), NULL, NULL) == ERR_SUCCESS);
  assert(process_new(&process_type_peer, &peer));
  start();
  now = UINT32_MAX - 31;
  queue(136);
  process_run();
  expect(16);
  now = 32; /* 64 ms across wrap */
  queue(136);
  process_run();
  expect(17);
  now += 32768;
  queue(136);
  process_run();
  expect(17);

  now += 64;
  queue(136);
  process_run(); /* Leave 18 in the only output slot. */
  unsigned before = reads;
  queue(136);
  for (int i = 0; i < 20; ++i) {
    now += 1000;
    tick();
  }
  assert(reads == before && ipc_pipe_available(stage.base.pipein) == 1);
  assert(stage.state.integral_q16 == 2 * 65536L);
  expect(18);
  tick(); /* Resume with the old bias, no integration of blocked time. */
  expect(18);
  assert(reads == before + 1);

  race = true;
  now += 128;
  queue(136);
  process_run();
  expect(99);
  assert(process_is_idle() && ipc_pipe_available(stage.base.pipein) == 1);
  assert(stage.state.integral_q16 == 2 * 65536L);
  race = false;
  process_poll(&stage.base);
  process_run();
  expect(18);

  process_disconnect(&stage.base);
  queue(136);
  tick();
  assert(ipc_pipe_available(stage.base.pipein) == 1);
  assert(process_connect_pipe(&stage.base, &output));
  now += 1024;
  tick();
  expect(18);

  /* Destroy while waiting for room. No command from this instance
   * can escape into a replacement using the same address. */
  uint8_t marker = 42;
  assert(ipc_pipe_write(&output, &marker, 1));
  queue(255);
  process_run();
  process_destroy(&stage.base);
  process_run();
  assert(stage.base.state == PROCESS_STATE_NONE);
  expect(marker);
  start();
  tick();
  assert(!ipc_pipe_available(&output));
  queue(136);
  process_run();
  expect(16);

  /* Pre-connected input and coalesced polls. A tickless observer
   * still gets its queued event on the turn that advances one sample. */
  process_destroy(&stage.base);
  process_run();
  assert(process_new(&process_type_pi, &stage));
  ipc_pipe_t external;
  uint8_t data[4], burst[] = {1, 2, 3};
  assert(ipc_pipe_init(&external, data, sizeof(data), process_ipc_wake, &stage.base) == ERR_SUCCESS);
  stage.base.pipein = &external;
  stage.base.has_pipein = 1;
  stage.config.reverse = true;
  stage.config.kp_q4 = 16;
  stage.config.high = 255;
  assert(process_connect_pipe(&stage.base, &output));
  process_run();
  assert(ipc_pipe_write(&external, burst, 3) == 3);
  assert(process_pause(&stage.base));
  process_run();
  assert(ipc_pipe_available(&external) == 3);
  assert(process_resume(&stage.base));
  for (unsigned i = 0; i < 3; ++i) {
    before = ticks;
    assert(process_post(&peer.base, EVENT_INTERVAL, NULL));
    process_run();
    assert(ticks == before + 1);
    expect(burst[i]);
    assert(ipc_pipe_available(&external) == 2 - i);
  }
  assert(process_is_idle());
  return 0;
}
