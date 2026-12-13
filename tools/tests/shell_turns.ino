/* Time complete scheduler passes while the example processes serial input.
 * The final UART report and tick source are outside the measured region. */
#include <protoduino.h>
#include <sys/uart.h>
#define loop lab_loop
#include "../../examples/5-systems/46-shell-lab/46-shell-lab.ino"
#undef loop

static void emit(char c)
{
  while (!uart0_tx_is_available()) {}
  uart0_tx_write8(c);
}
static uint32_t longest;
static bool done;
void loop(void)
{
  if (done) return;
  tick_run();
  uint32_t start = micros();
  process_run();
  uint32_t elapsed = micros() - start;
  if (elapsed > longest) longest = elapsed;
  if (start < 300000) return;
  done = true;
  emit('\n');
  emit('T');
  for (uint32_t div = 100000; div; div /= 10)
    emit('0' + (longest / div) % 10);
  emit(a.base.state == PROCESS_STATE_CALLED && !console.len && !console.list ? '+' : '-');
  emit('\n');
}
