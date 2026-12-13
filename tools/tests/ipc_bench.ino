/* The same 64 scheduler turns with the transport disabled or enabled.
 * One publication and two queued ticks every four turns. A direct pair
 * also needs two event turns, so all builds get the same tick schedule. */
#include <protoduino.h>
#include <sys/ipc_messages.h>
#include <sys/uart.h>

static bool ok;
static uint8_t turns, ticks;
static uint32_t due, elapsed, longest;
#if IPC_CONF_CHANNELS
IPC_CHANNEL(samples, 2);
#endif
#if IPC_MESSAGES_ENABLED
static char text[] = "21°C";
static const ipc_msg_t sample = {1, 1, {text}};
#endif

PROCESS(sender, "sender", 2);
PROCESS_THREAD(sender, ev, data)
{
  (void)pt_process;
  (void)data;
  if (ev == EVENT_INTERVAL) ++ticks;
#if IPC_CONF_CHANNELS
  if (ev == PROCESS_EVENT_POLL)
    ok &= ipc_publish(&samples, &sample) == IPC_PUBLISHED;
#elif IPC_CONF_ROUTES
  if (ev == PROCESS_EVENT_POLL) {
    ipc_send_result_t sent = ipc_send(pt_process, &sample);
    ok &= sent.accepted == 2 && !sent.rejected;
  }
#endif
  return PT_WAITING;
}

#if IPC_CONF_CHANNELS
PROCESS_DEFINE(sink, "sink", 3, uint8_t count; ipc_delivery_t delivery;);
#else
PROCESS_DEFINE(sink, "sink", 3, uint8_t count;);
#endif
PROCESS_INSTANCE(sink, a);
PROCESS_INSTANCE(sink, b);

PROCESS_THREAD(sink, ev, data)
{
  (void)data;
  if (ev == (IPC_CONF_ROUTES ? PROCESS_EVENT_MSG : PROCESS_EVENT_POLL)) {
    process_sink_t *self = PROCESS_SELF(sink);
#if IPC_CONF_CHANNELS
    if (!ipc_receive(&self->delivery)) {
      ok = false;
      return PT_WAITING;
    }
    ok &= self->delivery.message == &sample && self->delivery.message->argv[0] == text;
    ok &= ipc_release(&self->delivery);
#elif IPC_CONF_ROUTES
    ok &= data == &sample && ((const ipc_msg_t *)data)->argv[0] == text;
#endif
    ++self->count;
  }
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
  ok = process_new(&process_type_sender, &sender) != NULL;
  ok &= process_new(&process_type_sink, &a) != NULL;
  ok &= process_new(&process_type_sink, &b) != NULL;
#if IPC_CONF_CHANNELS
  ok &= ipc_bind(&samples, &sender.base);
  ok &= ipc_subscribe(&sender.base, &a.base, IPC_ALL);
  ok &= ipc_subscribe(&sender.base, &b.base, IPC_LATEST);
#elif IPC_CONF_ROUTES
  ok &= ipc_subscribe(&sender.base, &a.base, IPC_DIRECT);
  ok &= ipc_subscribe(&sender.base, &b.base, IPC_DIRECT);
#endif
  process_run();
  due = micros();
}

void loop()
{
  if (turns >= 64 || (int32_t)(micros() - due) < 0) return;
  due += 1000;
  if (!(turns & 3)) process_poll(&sender.base);
  if (!(turns & 3) || (turns & 3) == 3)
    ok &= process_post(NULL, EVENT_INTERVAL, NULL) != 0;
  uint32_t start = micros();
  process_run();
  uint32_t duration = micros() - start;
  elapsed += duration;
  if (duration > longest) longest = duration;
  ++turns;
  if (turns == 64) {
    ok &= process_is_idle() && ticks == 32;
    ok &= a.count == (IPC_MESSAGES_ENABLED ? 16 : 0) && b.count == a.count;
    send("us 64 turns, max, ticks, deliveries");
    number(elapsed);
    number(longest);
    number(ticks);
    number(a.count + b.count);
    send(ok && longest < 1000 ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
  }
}
