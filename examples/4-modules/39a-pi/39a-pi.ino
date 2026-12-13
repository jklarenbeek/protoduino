/* Replay a cooling controller trace on UART0 at 9600 baud.
 * Each line is a duty command. For a live pipeline, omit PI_CONF_NOW_MS
 * to use the board clock and connect a byte sensor and an output process.
 *
 * The same reading of 136 gives 016, 017, 020, 024, 032 as time passes.
 * Two high readings give 200, 200. At the target the command returns to
 * 016 immediately, then 004, 000, 000, 008 on the low side.
 */
#include <protoduino.h>
#include <sys/uart.h>
static uint16_t sample_ms;
#define PI_CONF_NOW_MS() sample_ms
#include <mod/pi.h>

PROCESS_INSTANCE(pi, controller);
static const uint16_t time_ms[] = {0,64,256,512,1024,2048,3072,4096,4608,5120,6144,7168};
static const uint8_t samples[] = {136,136,136,136,136,255,255,128,124,124,124,128};
static uint8_t next_sample, storage[2];
static ipc_pipe_t output;
static uint8_t line[] = "000\r\n";
static uint8_t position = sizeof(line) - 1;

void setup()
{
  uart0_open(UART_BAUD_9600);
  process_init(NULL);
  ipc_pipe_init(&output, storage, sizeof(storage), NULL, NULL);
  process_new(&process_type_pi, &controller);
  // Target 128, proportional gain 2, integral gain 1/512 per ms.
  controller.config = {128, 32, 128, 0, 200, true};
  process_connect_pipe(&controller.base, &output);
}

void loop()
{
  process_run();
  if (position < sizeof(line) - 1) {
    if (uart0_tx_is_available()) uart0_tx_write8(line[position++]);
    return;
  }
  uint8_t command;
  if (ipc_pipe_read(&output, &command, 1)) {
    line[0] = '0' + command / 100;
    line[1] = '0' + command / 10 % 10;
    line[2] = '0' + command % 10;
    position = 0;
  } else if (next_sample < sizeof(samples)) {
    sample_ms = time_ms[next_sample];
    if (ipc_pipe_write(controller.base.pipein, &samples[next_sample], 1))
      ++next_sample;
  }
}
