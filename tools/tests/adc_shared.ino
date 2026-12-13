/* Exercise ownership during a conversion. Only explicit ticks are posted. */
#define ADC_CONF_ASYNC 1
#include <protoduino.h>
#include <mod/sense.h>
#include <mod/vcc.h>
#include <sys/uart.h>

PROCESS_INSTANCE(sense, a);
PROCESS_INSTANCE(sense, b);
PROCESS_INSTANCE(vcc, supply);
static adc_bus_t bus;
static ipc_pipe_t out_a, out_b;
static uint8_t bytes_a[2], bytes_b[2];

static void attach(process_sense_t *p, ipc_pipe_t *out, uint8_t *bytes, uint8_t channel)
{
  process_new(&process_type_sense, p);
  ipc_pipe_init(out, bytes, 2, NULL, NULL);
  p->base.pipeout = out;
  p->base.has_pipeout = 1;
  p->adc = &bus;
  sense_pin(&p->sense, channel);
  process_run();
}

static bool sample(ipc_pipe_t *pipe, uint8_t expected)
{
  uint8_t byte;
  for (uint16_t turns = 0; turns < 500; ++turns) {
    process_run();
    if (ipc_pipe_read(pipe, &byte, 1)) return byte == expected;
  }
  return false;
}

static bool idle()
{
  return !bus.owner && bus.conversion.phase == ADC_IDLE && !(ADCSRA & _BV(ADEN));
}

static void tick(struct process *p)
{
  process_post(p, EVENT_TICK, NULL);
  process_run();
}

#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)
static int exercise()
{
  adc_conversion_t conversion;
  uint16_t value = 0xaaaa;
  adc_begin(&conversion, SENSE_PIN(3), UINT32_MAX - 100);
  CHECK(!adc_step(&conversion, 898, 1000, &value) && conversion.phase == ADC_SETTLING);
  CHECK(!adc_step(&conversion, 899, 1000, &value) && conversion.phase == ADC_DISCARD);
  adc_cancel(&conversion);
  CHECK(!adc_step(&conversion, 999, 1000, &value) && value == 0xaaaa && idle());

  attach(&a, &out_a, bytes_a, 3);
  attach(&b, &out_b, bytes_b, 0);
  tick(NULL);
  CHECK(bus.owner == &a.base);
  CHECK(sample(&out_a, 127));
  CHECK(sample(&out_b, 51) && idle());
  sense_supply(&b.sense);
  tick(&b.base);
  CHECK(sample(&out_b, 50) && idle());
  sense_pin(&b.sense, 0);

  // A paused owner gives up the converter. It restarts on resume.
  tick(NULL);
  CHECK(bus.owner == &a.base && process_pause(&a.base));
  CHECK(sample(&out_b, 51) && idle() && !ipc_pipe_available(&out_a));
  CHECK(process_resume(&a.base) && sample(&out_a, 127) && idle());

  // No work on full pipes. Releasing a connection mid-sample is safe.
  uint8_t byte = 0x42;
  CHECK(ipc_pipe_write(&out_a, &byte, 1));
  tick(&a.base);
  CHECK(idle() && ipc_pipe_read(&out_a, &byte, 1) && byte == 0x42);
  tick(&a.base);
  CHECK(bus.owner == &a.base);
  process_disconnect(&a.base);
  process_run();
  CHECK(idle() && !ipc_pipe_available(&out_a));
  a.base.pipeout = &out_a;
  a.base.has_pipeout = 1;

  // A channel change must not publish the previous channel's sample.
  tick(&a.base);
  sense_pin(&a.sense, 0);
  CHECK(sample(&out_a, 51) && idle());
  sense_pin(&a.sense, 3);

  // A cancelled waiter cannot shut down the owner's ADC.
  tick(NULL);
  process_destroy(&b.base);
  process_run();
  CHECK(b.base.state == PROCESS_STATE_NONE && bus.owner == &a.base);
  CHECK(sample(&out_a, 127) && idle());

  // Cancel the owner during the first conversion. The waiter can finish.
  attach(&b, &out_b, bytes_b, 0);
  tick(NULL);
  for (int i = 0; i < 500 && bus.conversion.phase == ADC_SETTLING; ++i) process_run();
  CHECK(bus.owner == &a.base && bus.conversion.phase == ADC_DISCARD);
  process_destroy(&a.base);
  CHECK(sample(&out_b, 51) && idle() && !ipc_pipe_available(&out_a));
  CHECK(a.base.state == PROCESS_STATE_NONE);

  // Hold the voltage line after its first byte. The sensor must be
  // able to finish a sample before the reader takes that byte.
  process_new(&process_type_vcc, &supply);
  supply.adc = &bus;
  CHECK(process_connect_pipe(&supply.base, &out_a));
  process_run();
  supply.period.start -= supply.period.interval + 1;
  tick(&supply.base);
  CHECK(bus.owner == &supply.base);
  for (int i = 0; i < 500 && !ipc_pipe_available(&out_a); ++i) process_run();
  CHECK(idle() && ipc_pipe_available(&out_a) == 1);
  tick(&b.base);
  CHECK(sample(&out_b, 51) && idle());
  for (const char *p = "5.0V\r\n"; *p; ++p) {
    CHECK(ipc_pipe_read(&out_a, &byte, 1) && byte == *p);
    process_poll(&supply.base);
    process_run();
  }
  CHECK(!ipc_pipe_available(&out_a) && idle());
  return 0;
}

void setup()
{
  process_init(NULL);
  uart0_open(UART_BAUD_9600);
  int failure = exercise();
  char result[] = "FAIL 000\n<DONE>";
  for (int i = 7, n = failure; i >= 5; --i, n /= 10) result[i] = '0' + n % 10;
  const char *p = failure ? result : "PASS shared ADC\n<DONE>";
  while (*p) {
    while (!uart0_tx_is_available()) {}
    uart0_tx_write8(*p++);
  }
}

void loop() {}
