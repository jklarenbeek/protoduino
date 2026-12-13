/* 64 true-clock turns at intervals of 2, 4, 6 and 8 ms. Compare the
 * existing curve with a PI stage on identical input and observer traffic. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>
#ifndef PI_BENCH_ENABLED
#define PI_BENCH_ENABLED 1
#endif
#if PI_BENCH_ENABLED
#include <mod/pi.h>
PROCESS_INSTANCE(pi, stage);
#else
#include <mod/curve.h>
PROCESS_INSTANCE(curve, stage);
#endif

PROCESS_DEFINE(observer, "observer", 3, uint8_t turns;);
PROCESS_INSTANCE(observer, peer);
PROCESS_THREAD(observer, ev, data)
{
  (void)data;
  if (ev == EVENT_INTERVAL) ++PROCESS_SELF(observer)->turns;
  return PT_WAITING;
}

static const uint8_t levels[] = {160, 160, 255, 128, 124, 96, 0, 128};
static ipc_pipe_t output;
static uint8_t bytes[2], index_in_trace;
static uint16_t trace;
static uint32_t due, total, longest;
static bool ok;

static void send_text(const char *s)
{
  while (*s) {
    while (!uart0_tx_is_available()) {}
    uart0_tx_write8(*s++);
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
#if PI_BENCH_ENABLED
  ok &= process_new(&process_type_pi, &stage) != NULL;
  stage.config = {128, 32, 128, 0, 200, true};
#else
  ok &= process_new(&process_type_curve, &stage) != NULL;
  stage.curve = {128, 228, 0, 200};
#endif
  ok &= process_connect_pipe(&stage.base, &output);
  ok &= process_new(&process_type_observer, &peer) != NULL;
  process_run();
  due = (micros() / 1000UL + 1) * 1000UL + 300;
}

void loop()
{
  if (index_in_trace >= 64 || (int32_t)(micros() - due) < 0) return;
  due += ((index_in_trace & 3) + 1) * 2000UL;
  ok &= ipc_pipe_write(stage.base.pipein, &levels[index_in_trace >> 3], 1) == 1;
  ok &= process_post(&peer.base, EVENT_INTERVAL, NULL) != 0;
  uint32_t start = micros();
  process_run();
  uint32_t elapsed = micros() - start;
  total += elapsed;
  if (elapsed > longest) longest = elapsed;
  uint8_t command = 0;
  ok &= ipc_pipe_read(&output, &command, 1) == 1;
  trace = (uint16_t)(trace * 31u + command);
  ++index_in_trace;
  ok &= process_is_idle() && peer.turns == index_in_trace;

  if (index_in_trace == 64) {
    send_text("us 64 turns, max, observer, stage B, trace");
    number(total);
    number(longest);
    number(peer.turns);
    number(sizeof(stage));
    number(trace);
    ok &= trace == (PI_BENCH_ENABLED ? 62498 : 9216);
    send_text(ok && longest < 1000 ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
  }
}
