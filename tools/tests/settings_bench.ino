/* Change three settings every 64 ms and read them back before the next
 * transaction. Measure each scheduler dispatch with a second process. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>
#define SETTINGS(X) X(a, 11, "first") X(b, 22, "second") X(c, 33, "third")
#define SETTINGS_CONF_AT 32
#include <sys/settings.h>

#if SETTINGS_CONF_RECOVERABLE
static settings_writer_t writer;
static bool writing;
static uint8_t values[SETTINGS_COUNT];
#else
static uint8_t values[SETTINGS_COUNT + 1];
#endif
static uint8_t sample, ticks;
static uint32_t due, total, longest;
static bool ok;

PROCESS(worker, "worker", 3);
PROCESS_THREAD(worker, ev, data)
{
  (void)pt_process;
  (void)data;
  if (ev != EVENT_INTERVAL) return PT_WAITING;
  if (!(sample & 63)) {
#if SETTINGS_CONF_RECOVERABLE
    if (writing) {
      ok = false;
      return PT_WAITING;
    }
#endif
    for (uint8_t i = 0; i < SETTINGS_COUNT; ++i) values[i] = sample + i;
#if SETTINGS_CONF_RECOVERABLE
    writing = settings_save(&writer, values);
    ok &= writing;
#else
    values[SETTINGS_COUNT] = SETTINGS_MARK ^ SETTINGS_COUNT;
    eeprom_update_block(values, (void *)SETTINGS_CONF_AT, sizeof(values));
#endif
  }
#if SETTINGS_CONF_RECOVERABLE
  if (writing) writing = !settings_step(&writer);
#endif
  if ((sample & 63) == 63) {
#if SETTINGS_CONF_RECOVERABLE
    ok &= !writing;
#endif
    uint16_t slot = settings_active();
    for (uint8_t i = 0; i < SETTINGS_COUNT; ++i) ok &= settings_value(slot, i) == values[i];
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
  ok = true;
  ok &= process_new(&process_type_worker, &worker) != NULL;
  ok &= process_new(&process_type_observer, &observer) != NULL;
  process_run();
  due = micros();
}

void loop()
{
  if (sample >= 192 || (int32_t)(micros() - due) < 0) return;
  due += 1000;
  ok &= process_post(NULL, EVENT_INTERVAL, NULL) != 0;
  uint32_t start = micros();
  process_run();
  uint32_t elapsed = micros() - start;
  total += elapsed;
  if (elapsed > longest) longest = elapsed;
  ++sample;
  ok &= process_is_idle() && ticks == sample;
  if (sample == 192) {
    send("us 192 turns, max, ticks, writer B");
    number(total);
    number(longest);
    number(ticks);
#if SETTINGS_CONF_RECOVERABLE
    number(sizeof(writer));
#else
    number(0);
#endif
    send(ok && longest < 1000 ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
  }
}
