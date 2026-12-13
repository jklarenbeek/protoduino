/* One startup notification, two independent outputs. Build all files
 * with -DIPC_CONF_ROUTES=2 -DIPC_MSG_MAX_ARGS=1
 *      -DPROCESS_CONF_NO_PROCESS_NAMES=1 -DPROCESS_CONF_PIPELINES=0
 * Two posts fit in an ATtiny's default event queue. PB0 and PB1 go
 * high when the respective consumers run. PB2 indicates a setup or
 * queue failure. Use a static descriptor even if the source exits.
 */
#include <protoduino.h>
#include <sys/ipc_messages.h>
#include <avr/io.h>

#if IPC_CONF_ROUTES < 2
#error "54-notify needs -DIPC_CONF_ROUTES=2"
#endif

static const ipc_msg_t ready = {1, 0, {NULL}};

PROCESS(startup, "startup", 1);
PROCESS_THREAD(startup, ev, data)
{
  (void)data;
  if (ev == PROCESS_EVENT_INIT) {
    ipc_send_result_t sent = ipc_send(pt_process, &ready);
    if (sent.accepted != 2) PORTB |= _BV(PB2);
  }
  return PT_FINALIZED;
}

PROCESS_DEFINE(output, "output", 2, uint8_t mask;);
PROCESS_INSTANCE(output, led);
PROCESS_INSTANCE(output, enable);

PROCESS_THREAD(output, ev, data)
{
  if (ev == PROCESS_EVENT_MSG && data == &ready)
    PORTB |= PROCESS_SELF(output)->mask;
  return PT_WAITING;
}

void setup()
{
  DDRB |= _BV(PB0) | _BV(PB1) | _BV(PB2);
  process_init(NULL);
  process_new(&process_type_startup, &startup);
  process_new(&process_type_output, &led);
  process_new(&process_type_output, &enable);
  led.mask = _BV(PB0);
  enable.mask = _BV(PB1);
  if (!ipc_subscribe(&startup.base, &led.base, IPC_DIRECT) ||
      !ipc_subscribe(&startup.base, &enable.base, IPC_DIRECT))
    PORTB |= _BV(PB2);
}

void loop() { process_run(); }
