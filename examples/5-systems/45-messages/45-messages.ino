/* Build with -DIPC_CONF_CHANNELS=1 -DIPC_CONF_SUBSCRIBERS=2.
 * Run at 115200 baud. Each byte written to temp requests one sample.
 *
 *   join screen serial:0
 *   join log serial:0
 *   sub temp screen latest
 *   sub temp log all
 *   ipc
 *   write temp x
 *   stop log
 *   write temp xyz
 *   cont log
 *   unsub temp screen
 *   write temp x
 *
 * screen and log borrow the same UTF-8 bytes. Their ordinary output
 * pipes are independent of their subscriptions. With log paused, the
 * third request waits for the two-slot channel to have room again.
 */
#include <protoduino.h>
#include <sys/ipc_messages.h>
#include <sys/tick.h>
#include <sys/idle.h>
#include <mod/shell.h>

#if !IPC_CONF_CHANNELS || IPC_CONF_SUBSCRIBERS < 2
#error "45-messages needs -DIPC_CONF_CHANNELS=1 -DIPC_CONF_SUBSCRIBERS=2"
#endif

IPC_CHANNEL(temperature, 2);
static char reading[] = "21°C\r\n";
static const ipc_msg_t sample = {1, 1, {reading}};

PROCESS_DEFINE(temp, "temp", 3,
  ipc_pipe_t requests;
  uint8_t bytes[8], request;
  bool pending;
);

PROCESS_THREAD(temp, ev, data)
{
  process_temp_t *self = PROCESS_SELF(temp);
  (void)data;
  if (ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
  if (ev == PROCESS_EVENT_INIT) {
    ipc_pipe_init(&self->requests, self->bytes, sizeof(self->bytes), process_ipc_wake, pt_process);
    PROCESS_SET_PIPEIN(&self->requests);
    if (!ipc_bind(&temperature, pt_process)) return PT_FINALIZED;
  }
  if (ev == PROCESS_EVENT_POLL &&
      (self->pending || ipc_pipe_read(PROCESS_PIPEIN(), &self->request, 1))) {
    self->pending = ipc_publish(&temperature, &sample) == IPC_WOULD_BLOCK;
    if (!self->pending && ipc_pipe_available(PROCESS_PIPEIN())) process_poll(pt_process);
  }
  return PT_WAITING;
}

static ptstate_t report(struct process *p, process_event_t ev, ipc_delivery_t *d, uint8_t label)
{
  if (ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
  if (ev == PROCESS_EVENT_POLL && ipc_receive(d)) {
    const ipc_msg_t *m = d->message;
    // The sample format is a type 1, one-argument UTF-8 string.
    if (p->has_pipeout && m->type == 1 && m->argc == 1 && m->argv[0]) {
      const char *text = (const char *)m->argv[0];
      size_t n = strlen(text);
      if (ipc_pipe_space(p->pipeout) >= n + 1) {
        ipc_pipe_write(p->pipeout, &label, 1);
        ipc_pipe_write(p->pipeout, (const uint8_t *)text, n);
      }
    }
    ipc_release(d); // serial output is best effort, never hold up the source
  }
  return PT_WAITING;
}

PROCESS_DEFINE(screen, "screen", 3, ipc_delivery_t delivery;);
PROCESS_THREAD(screen, ev, data)
{
  (void)data;
  return report(pt_process, ev, &PROCESS_SELF(screen)->delivery, 'S');
}

PROCESS_DEFINE(logbook, "log", 3, ipc_delivery_t delivery;);
PROCESS_THREAD(logbook, ev, data)
{
  (void)data;
  return report(pt_process, ev, &PROCESS_SELF(logbook)->delivery, 'L');
}

PROCESS_INSTANCE(shell, console);
PROCESS_INSTANCE(temp, sensor);
PROCESS_INSTANCE(screen, display);
PROCESS_INSTANCE(logbook, logger);

SHELL_MODULES_BEGIN
  SHELL_MODULE(temp, sensor)
  SHELL_MODULE(screen, display)
  SHELL_MODULE(logbook, logger)
SHELL_MODULES_END

void setup()
{
  process_init(&console.base);
  process_new(&process_type_serial_process0, &serial_process0_proc);
  serial_process0_proc.baud = 115200;
  process_new(&process_type_shell, &console);
  process_new(&process_type_temp, &sensor);
  process_new(&process_type_screen, &display);
  process_new(&process_type_logbook, &logger);
}

void loop() { process_loop(); }
