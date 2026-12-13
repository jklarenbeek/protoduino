/* 64 broadcasts at 1 ms. The same producer and observer run in both
 * builds. Drain four bytes per turn, optionally verifying each record. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>
#if RECORDS_BENCH_ENABLED
#include <lib/text/records_pipe.h>
static utf8_record_t reader;
#endif

static const uint8_t input[] = "ab🌍\r\n";
static uint8_t storage[8], sample, ticks;
static ipc_pipe_t in;
static uint32_t due, total, longest;
static bool ok;

PROCESS(worker, "worker", 3);
PROCESS_THREAD(worker, ev, data)
{
  (void)pt_process;
  (void)data;
  if (ev == EVENT_INTERVAL) {
#if RECORDS_BENCH_ENABLED
    utf8_record_status_t status = utf8_record_read(&reader, &in, 4, NULL, 6);
    if (sample & 1) ok &= status == UTF8_RECORD_END && reader.length == 6;
    else ok &= status == UTF8_RECORD_MORE;
#else
    const uint8_t *bytes;
    size_t n = ipc_pipe_peek(&in, &bytes);
    ok &= n == 4 && ipc_pipe_discard(&in, n) == 4;
#endif
  }
  return PT_WAITING;
}

PROCESS(observer, "observer", 3);
PROCESS_THREAD(observer, ev, data)
{
  (void)pt_process;
  (void)data;
  if (ev == EVENT_INTERVAL) ++ticks;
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
  ok = ipc_pipe_init(&in, storage, sizeof(storage), NULL, NULL) == ERR_SUCCESS;
  ok &= process_new(&process_type_worker, &worker) != NULL;
  ok &= process_new(&process_type_observer, &observer) != NULL;
  process_run();
  due = micros();
}

void loop()
{
  if (sample >= 64 || (int32_t)(micros() - due) < 0) return;
  due += 1000;
  ok &= ipc_pipe_write(&in, input + 4 * (sample & 1), 4) == 4;
  ok &= process_post(NULL, EVENT_INTERVAL, NULL) != 0;
  uint32_t start = micros();
  process_run();
  uint32_t elapsed = micros() - start;
  total += elapsed;
  if (elapsed > longest) longest = elapsed;
  ++sample;
  ok &= process_is_idle() && ticks == sample && !ipc_pipe_available(&in);
  if (sample == 64) {
    send("us 64 turns, max, ticks, reader B");
    number(total);
    number(longest);
    number(ticks);
#if RECORDS_BENCH_ENABLED
    number(sizeof(reader));
#else
    number(0);
#endif
    send(ok && longest < 1000 ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
  }
}
