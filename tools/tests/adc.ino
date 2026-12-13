/* Compare the same 16 AVR samples with and without ADC_CONF_ASYNC.
 * Queue a second process behind every measurement. No ticks arrive
 * between the request and its answer. */
#include <protoduino.h>
#include <mod/sense.h>
#include <sys/uart.h>

PROCESS_INSTANCE(sense, sensor);
PROCESS_DEFINE(observer, "observer", 3, uint8_t seen;);
PROCESS_INSTANCE(observer, observer);

PROCESS_THREAD(observer, ev, data)
{
  (void)data;
  if (ev == EVENT_DATA_RECV) ++PROCESS_SELF(observer)->seen;
  return PT_WAITING;
}

#if ADC_CONF_ASYNC
static adc_bus_t bus;
#endif
static ipc_pipe_t pipe_data;
static uint8_t bytes[2];

static void send(const char *text)
{
  while (*text) {
    while (!uart0_tx_is_available()) {}
    uart0_tx_write8(*text++);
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

static bool measure()
{
  uint32_t longest = 0, total = 0;
  uint8_t early = 0, sample = 0;
  for (uint8_t i = 0; i < 16; ++i) {
    if (!process_post(&sensor.base, EVENT_TICK, NULL) ||
        !process_post(&observer.base, EVENT_DATA_RECV, NULL)) return false;
    uint32_t start = micros();
    do {
      uint32_t t = micros();
      process_run();
      t = micros() - t;
      if (t > longest) longest = t;
      if (micros() - start > 10000) return false;
    } while (!ipc_pipe_available(&pipe_data));
    total += micros() - start;
    if (observer.seen == i + 1) ++early;
    if (!ipc_pipe_read(&pipe_data, &sample, 1) || sample < 127 || sample > 128) return false;
    process_run();
    if (observer.seen != i + 1 || (ADCSRA & _BV(ADEN))) return false;
  }
  send("sample, max turn us, total us, early events");
  number(sample);
  number(longest);
  number(total);
  number(early);
  return ADC_CONF_ASYNC ? early == 16 && longest < 500 : early == 0;
}

void setup()
{
  process_init(NULL);
  uart0_open(UART_BAUD_9600);
  process_new(&process_type_sense, &sensor);
  process_new(&process_type_observer, &observer);
  ipc_pipe_init(&pipe_data, bytes, sizeof(bytes), NULL, NULL);
  sensor.base.pipeout = &pipe_data;
  sensor.base.has_pipeout = 1;
  sense_pin(&sensor.sense, 3);
#if ADC_CONF_ASYNC
  sensor.adc = &bus;
#endif
  process_run();
  process_run();
  send(measure() ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}

void loop() {}
