#include <assert.h>
#include <stdint.h>
static uint16_t test_ms;
static unsigned clock_reads;
#define BUTTON_CONF_NOW() (++clock_reads, test_ms)
#include <mod/button.h>

typedef struct {
  bool down;
  unsigned reads, wakes;
  ipc_pipe_t pipe;
  uint8_t bytes[2];
} input_t;

static bool sample(void *ctx)
{
  input_t *p = ctx;
  ++p->reads;
  return p->down;
}

static void wake(void *ctx)
{
  ++((input_t *)ctx)->wakes;
}

static void attach(process_button_t *key, input_t *p)
{
  assert(process_new(&process_type_button, key));
  key->read = sample;
  key->context = p;
  key->debounce_ms = 3;
  assert(ipc_pipe_init(&p->pipe, p->bytes, sizeof(p->bytes), wake, p) == ERR_SUCCESS);
  assert(process_connect_pipe(&key->base, &p->pipe));
  process_run();
  assert(process_is_idle());
}

static void tick(uint16_t now)
{
  test_ms = now;
  assert(process_post(NULL, EVENT_INTERVAL, NULL));
  process_run();
  assert(process_is_idle());
}

static void expect(input_t *p, uint8_t expected)
{
  uint8_t byte;
  assert(ipc_pipe_read(&p->pipe, &byte, 1) == 1 && byte == expected);
  assert(!ipc_pipe_available(&p->pipe));
}

PROCESS_INSTANCE(button, a);
PROCESS_INSTANCE(button, b);

int main(void)
{
  static input_t left, right;
  process_init(NULL);
  attach(&a, &left);
  attach(&b, &right);
  process_poll(&a.base);
  assert(process_post(NULL, EVENT_INTERVAL, &left));
  process_run();
  assert(!left.reads && !right.reads);

  left.down = right.down = true;
  tick(65534);
  tick(0);
  assert(!left.wakes && !right.wakes);
  tick(1);
  assert(left.reads == 3 && right.reads == 3 && left.wakes == 1 && right.wakes == 1);
  expect(&right, BUTTON_PRESS);

  /* The first reader has left its press in the only slot. */
  left.down = right.down = false;
  tick(2);
  tick(5);
  expect(&right, BUTTON_RELEASE);
  expect(&left, BUTTON_PRESS);
  tick(6);
  expect(&left, BUTTON_RELEASE);
  assert(left.wakes == 2 && right.wakes == 2);

  /* A complete cycle behind a full pipe cancels. */
  uint8_t sentinel = 0xaa;
  assert(ipc_pipe_write(&left.pipe, &sentinel, 1));
  left.down = true;
  tick(10);
  tick(13);
  left.down = false;
  tick(14);
  tick(17);
  expect(&left, sentinel);
  clock_reads = 0;
  tick(18);
  assert(left.wakes == 3 && !clock_reads);

  left.down = true;
  tick(20);
  unsigned before = left.reads;
  assert(process_pause(&a.base));
  left.down = false;
  tick(25);
  assert(process_resume(&a.base));
  process_run();
  assert(left.reads == before);
  tick(26);
  assert(left.wakes == 3);

  /* Reuse storage halfway through a press, then disconnect while held. */
  left.down = true;
  tick(30);
  process_destroy(&a.base);
  process_run();
  assert(a.base.state == PROCESS_STATE_NONE && process_is_idle());
  attach(&a, &left);
  tick(40);
  assert(left.wakes == 3);
  tick(43);
  expect(&left, BUTTON_PRESS);
  process_disconnect(&a.base);
  tick(44);
  assert(process_connect_pipe(&a.base, &left.pipe));
  tick(45);
  expect(&left, BUTTON_PRESS);
  assert(left.wakes == 5 && right.wakes == 2);
#if BUTTON_CONF_TIMING
  b.hold_ms = 5;
  b.repeat_ms = 3;
  right.down = true;
  tick(50);
  tick(53);
  tick(58); /* Full pipe drops hold. */
  expect(&right, BUTTON_PRESS);
  tick(59);
  assert(!ipc_pipe_available(&right.pipe));
  tick(61);
  tick(64); /* Full pipe drops one repeat. */
  expect(&right, BUTTON_REPEAT);
  tick(65);
  assert(!ipc_pipe_available(&right.pipe));
  right.down = false;
  tick(67);
  tick(70);
  expect(&right, BUTTON_RELEASE);
#endif
  return 0;
}
