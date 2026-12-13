/* Select one value from borrowed input. Switch each text format off with
 * FIELD_CONF_*, or set STREAM_NMEA=0 to omit the timed serial replay. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>
#include <lib/text/fields.h>
#ifndef STREAM_NMEA
#define STREAM_NMEA 1
#endif
#if STREAM_NMEA
#include <lib/text/nmea.h>
static nmea_t decoder;
static const char wire[] CC_PROGMEM =
  "$GPTXT,1,1,02,READY*06\r\n$GPTXT,1,1,02,READY*07\r\n$GPTXT,1,1,02,READY*06\r\n";
static uint32_t due;
static uint8_t accepted, damaged;
#endif
#ifndef STREAM_BUDGET
#define STREAM_BUDGET 4
#endif
#if STREAM_BUDGET < 1 || STREAM_BUDGET > 255
#error "Choose 1..255 input bytes per turn"
#endif

static uint8_t output[12], position, stage;
static bool ok = true, done;
#if FIELD_CONF_KV || FIELD_CONF_CSV || FIELD_CONF_JSON
static field_reader_t reader;
static void record(field_format_t format, const char *input)
{
  if (!position) field_begin(&reader, format, "x", 1, output, sizeof(output));
  for (uint8_t i = 0; i < STREAM_BUDGET; ++i) {
    uint8_t c = pgm_read_byte(input + position++);
    if (c) field_feed(&reader, &c, 1);
    else {
      int32_t number;
      ok &= field_finish(&reader) == FIELD_OK && field_i32(output, reader.length, &number) && number == 42;
      position = 0;
      ++stage;
      break;
    }
  }
}
#endif

PROCESS_DEFINE(stream, "stream", 3, );
PROCESS_INSTANCE(stream, worker);
PROCESS_THREAD(stream, ev, data)
{
  (void)ev; (void)data;
  switch (stage) {
#if FIELD_CONF_KV
    case 0: record(FIELD_KV, PSTR("room=café&x=42&v=1")); break;
#else
    case 0: ++stage; break;
#endif
#if FIELD_CONF_CSV
    case 1: record(FIELD_CSV, PSTR("\"café,😊\",\"42\",3")); break;
#else
    case 1: ++stage; break;
#endif
#if FIELD_CONF_JSON
    case 2: record(FIELD_JSON, PSTR("{\"room\":\"café\",\"x\":42}")); break;
#else
    case 2: ++stage; break;
#endif
#if STREAM_NMEA
    case 3:
      nmea_begin(&decoder, 4, output, sizeof(output));
      due = micros();
      ++stage;
      break;
    case 4: {
      uint32_t now = micros();
      if ((int32_t)(now - due) < 0) break;
      due += 2084; /* 4800 baud, ten bits per byte */
      nmea_result_t rc = nmea_byte(&decoder, pgm_read_byte(wire + position++), now);
      if (rc == NMEA_OK) {
        ++accepted;
        ok &= decoder.length == 5 && !memcmp(output, "READY", 5);
      } else if (rc == NMEA_CHECKSUM) ++damaged;
      else ok &= rc == NMEA_MORE;
      if (position == sizeof(wire) - 1) {
        ok &= accepted == 2 && damaged == 1;
        ++stage;
      }
      break;
    }
#endif
    default: done = true; break;
  }
  if (!done) process_poll(pt_process);
  return PT_WAITING;
}
static void send(const char *s)
{
  while (*s) {
    while (!uart0_tx_is_available()) {}
    uart0_tx_write8(*s++);
  }
}
void setup()
{
  process_init(NULL);
  uart0_open(UART_BAUD_9600);
  process_new(&process_type_stream, &worker);
}
void loop()
{
  static uint32_t longest;
  if (done) return;
  uint32_t start = micros();
  process_run();
  uint32_t elapsed = micros() - start;
  if (elapsed > longest) longest = elapsed;
  if (!done) return;
  char buf[12], *p = buf + sizeof(buf);
  *--p = 0;
  ok &= longest < 1000;
  do { *--p = '0' + longest % 10; longest /= 10; } while (longest);
  send("max us ");
  send(p);
  send(ok ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}
