/* One broadcast per millisecond for two 64-sample rounds. Include the
 * source's real clock read and a second process in each measured turn. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>
#include <lib/input/button.h>
#include "button_wave.h"

#if BUTTON_BENCH_MODE == 0
/* Raw reference with the same input callback, one-byte output and retry. */
PROCESS_DEFINE(raw, "raw", 3,
  bool (*read)(void *);
  void *context;
  bool sent_pressed;
);
PROCESS_INSTANCE(raw, key);
PROCESS_THREAD(raw, ev, data)
{
  process_raw_t *self = PROCESS_SELF(raw);
  PROCESS_BEGIN();
  for (;;) {
    PROCESS_WAIT_EVENT_UNTIL(ev == EVENT_INTERVAL && !data);
    bool down = self->read(self->context);
    if (down != self->sent_pressed && pt_process->has_pipeout) {
      uint8_t edge = down ? BUTTON_PRESS : BUTTON_RELEASE;
      if (ipc_pipe_write(pt_process->pipeout, &edge, 1))
        self->sent_pressed = down;
    }
  }
  PROCESS_FINALLY()
  PROCESS_END();
}
/* Keep the reference table the same size in AVR RAM in all three modes. */
static const uint8_t expected_count = 6;
static const uint8_t expected[6] = {BUTTON_PRESS, BUTTON_RELEASE, BUTTON_PRESS,
                                    BUTTON_RELEASE, BUTTON_PRESS, BUTTON_RELEASE};
#else
#if BUTTON_BENCH_MODE == 2
#define BUTTON_CONF_TIMING 1
static const uint8_t expected_count = 4;
static const uint8_t expected[6] = {BUTTON_PRESS, BUTTON_HOLD, BUTTON_REPEAT, BUTTON_RELEASE};
#else
static const uint8_t expected_count = 2;
static const uint8_t expected[6] = {BUTTON_PRESS, BUTTON_RELEASE};
#endif
#include <mod/button.h>
PROCESS_INSTANCE(button, key);
#endif

PROCESS_DEFINE(observer, "observer", 3, uint8_t ticks;);
PROCESS_INSTANCE(observer, peer);
PROCESS_THREAD(observer, ev, data)
{
  (void)data;
  if (ev == EVENT_INTERVAL) ++PROCESS_SELF(observer)->ticks;
  return PT_WAITING;
}

static ipc_pipe_t output;
static uint8_t bytes[2], sample, count;
static uint32_t due, total, longest;
static bool ok;

static bool read_key(void *context)
{
  return button_down_at(*(uint8_t *)context & 63);
}

static void send_text(const char *s)
{
  while (*s) {
    while (!uart0_tx_is_available()) {}
    uart0_tx_write8((uint8_t)*s++);
  }
}

static void number(uint32_t n)
{
  char buf[12], *p = buf + sizeof(buf);
  *--p = 0;
  do {
    *--p = '0' + n % 10;
    n /= 10;
  } while (n);
  send_text(" ");
  send_text(p);
}

void setup()
{
  process_init(NULL);
  uart0_open(UART_BAUD_9600);
  ok = ipc_pipe_init(&output, bytes, sizeof(bytes), NULL, NULL) == ERR_SUCCESS;
#if BUTTON_BENCH_MODE == 0
  ok &= process_new(&process_type_raw, &key) != NULL;
#else
  ok &= process_new(&process_type_button, &key) != NULL;
  key.debounce_ms = 10;
#if BUTTON_CONF_TIMING
  key.hold_ms = 6;
  key.repeat_ms = 8;
#endif
#endif
  key.read = read_key;
  key.context = &sample;
  ok &= process_connect_pipe(&key.base, &output);
  ok &= process_new(&process_type_observer, &peer) != NULL;
  process_run();
  due = micros();
}

void loop()
{
  if (sample >= 128 || (int32_t)(micros() - due) < 0) return;
  due += 1000;
  ok &= process_post(NULL, EVENT_INTERVAL, NULL) != 0;
  uint32_t start = micros();
  process_run();
  uint32_t elapsed = micros() - start;
  total += elapsed;
  if (elapsed > longest) longest = elapsed;
  ok &= process_is_idle() && peer.ticks == sample + 1;
  uint8_t event;
  if (ipc_pipe_read(&output, &event, 1)) {
    ok &= count < expected_count && expected[count] == event;
    ++count;
  }
  if (!(++sample & 63)) {
    ok &= count == expected_count;
    count = 0;
  }
  if (sample == 128) {
    send_text("us 128 turns, max, source B");
    number(total);
    number(longest);
    number(sizeof(key));
    send_text(ok && longest < 1000 ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
  }
}
