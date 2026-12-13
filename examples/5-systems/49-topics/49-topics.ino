/* Build with -DIPC_CONF_CHANNELS=3 -DIPC_CONF_SUBSCRIBERS=3
 * -DIPC_CONF_BROKER=1. The first message reaches two readers of
 * topic 7. A third receives only topic 8 from a second publisher. */
#include <protoduino.h>
#include <sys/uart.h>
#include <mod/broker.h>
#if IPC_CONF_BROKER && (IPC_CONF_CHANNELS < 3 || IPC_CONF_SUBSCRIBERS < 3)
#error "Use three channels and at least three reader slots"
#endif
#if IPC_CONF_BROKER
IPC_CHANNEL(first, 1);
IPC_CHANNEL(second, 1);
PROCESS_INSTANCE(broker, router);
static char text[] = "21°C";
static const ipc_msg_t x = {7, 1, {text}}, y = {8, 1, {text}};
#endif
PROCESS_DEFINE(client, "client", 4,
  uint8_t count, topic;
);
PROCESS_INSTANCE(client, a);
PROCESS_INSTANCE(client, b);
PROCESS_INSTANCE(client, display);
PROCESS_INSTANCE(client, log_reader);
PROCESS_INSTANCE(client, alert);
static bool ok = true;

PROCESS_THREAD(client, ev, data)
{
  (void)data;
#if IPC_CONF_BROKER
  ipc_delivery_t loan = {};
  if (ev == PROCESS_EVENT_POLL && ipc_receive(&loan)) {
    process_client_t *c = PROCESS_SELF(client);
    ++c->count;
    c->topic = loan.message->type;
    ok &= loan.message->argv[0] == text && ipc_release(&loan);
  }
#endif
  return ev == PROCESS_EVENT_EXIT ? PT_FINALIZED : PT_WAITING;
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
  process_client_t *nodes[] = {&a, &b, &display, &log_reader, &alert};
  for (uint8_t i = 0; i < 5; ++i) ok &= process_new(&process_type_client, nodes[i]) != NULL;
#if IPC_CONF_BROKER
  ok &= process_new(&process_type_broker, &router) != NULL;
  process_run(); /* INIT binds the broker's output */
  ok &= ipc_bind(&first, &a.base) && ipc_bind(&second, &b.base);
  ok &= ipc_subscribe(&a.base, &router.base, IPC_ALL);
  ok &= ipc_subscribe(&b.base, &router.base, IPC_ALL);
  ok &= ipc_subscribe_topic(&router.base, &display.base, 7);
  ok &= ipc_subscribe_topic(&router.base, &log_reader.base, 7);
  ok &= ipc_subscribe_topic(&router.base, &alert.base, 8);
#else
  process_run();
#endif
}

void loop()
{
  static uint8_t turns;
  static uint32_t longest, total;
  if (turns == 128) return;
  uint32_t start = micros();
#if IPC_CONF_BROKER
  if (!(turns & 7)) {
    ok &= ipc_publish(&first, &x) == IPC_PUBLISHED;
    ok &= ipc_publish(&second, &y) == IPC_PUBLISHED;
  }
#endif
  process_run();
  uint32_t elapsed = micros() - start;
  if (elapsed > longest) longest = elapsed;
  total += elapsed;
  if (++turns < 128) return;
#if IPC_CONF_BROKER
  ok &= display.count == 16 && log_reader.count == 16 && alert.count == 16 &&
        display.topic == 7 && log_reader.topic == 7 && alert.topic == 8 &&
        !ipc_in_use(&first, &x) && !ipc_in_use(&second, &y);
#endif
  ok &= longest < 1000;
  send("us total max");
  for (uint8_t i = 0; i < 2; ++i) {
    uint32_t n = i ? longest : total;
    char buf[12], *p = buf + sizeof(buf);
    *--p = 0;
    do { *--p = '0' + n % 10; n /= 10; } while (n);
    send(" ");
    send(p);
  }
  send(ok ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}
