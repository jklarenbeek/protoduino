/* Force mailbox overflow before the remote reader starts draining.
 * Then race a blocked writer and a reader on each core through 32 wraps. */
#include <protoduino.h>
#include <sys/ipc_messages.h>
#include <sys/uart.h>

IPC_CHANNEL(samples, 2);
static char utf8[] = "21°C";
static const ipc_msg_t values[] = {{1, 1, {utf8}}, {2, 1, {utf8}}, {3, 1, {utf8}}};
static volatile bool ready, go, done;
static bool ok, remote_ok;
static uint8_t sent;
static uint8_t notices;

static void signal(volatile bool *flag)
{
  CC_MEMORY_BARRIER();
  *flag = true;
  PROCESS_CONF_WAKE();
}

static void wait_for(volatile bool *flag)
{
  while (!*flag) __asm volatile("wfe" ::: "memory");
  CC_MEMORY_BARRIER();
}

PROCESS_DEFINE(sink, "sink", 2, ipc_delivery_t d; uint8_t count; bool bad;);
PROCESS_INSTANCE(sink, local);
PROCESS_INSTANCE(sink, remote);
PROCESS_THREAD(sink, ev, data)
{
  (void)data;
  process_sink_t *self = PROCESS_SELF(sink);
  if (ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
  if (ev == PROCESS_EVENT_POLL && ipc_receive(&self->d)) {
    self->bad |= self->d.message != &values[self->count % 3] ||
                 self->d.message->argv[0] != utf8;
    ++self->count;
    self->bad |= !ipc_release(&self->d);
  }
  return PT_WAITING;
}

PROCESS(observer, "observer", 3);
PROCESS_THREAD(observer, ev, data)
{
  (void)pt_process;
  if (ev == PROCESS_EVENT_MSG && data == &values[0]) ++notices;
  return ev == PROCESS_EVENT_EXIT ? PT_FINALIZED : PT_WAITING;
}

PROCESS(sender, "sender", 1);
PROCESS_THREAD(sender, ev, data)
{
  (void)data;
  if (ev == PROCESS_EVENT_POLL && sent < 64) {
    ipc_result_t result = ipc_publish(&samples, &values[sent % 3]);
    if (result == IPC_PUBLISHED) {
      if (++sent < 64) process_poll(pt_process);
    } else {
      ok &= result == IPC_WOULD_BLOCK; // wait for a release to wake us
    }
  }
  return PT_WAITING;
}

void setup1()
{
  process_init(NULL);
  process_new(&process_type_sink, &remote);
  process_new(&process_type_observer, &observer);
  process_run();
  signal(&ready);
  wait_for(&go);
  while (remote.count < 64) process_run();
  remote_ok = remote.count == 64 && !remote.bad && notices == 1;
  process_destroy(&observer.base);
  process_destroy(&remote.base);
  while (remote.base.state != PROCESS_STATE_NONE || observer.base.state != PROCESS_STATE_NONE)
    process_run();
  process_new(&process_type_sink, &remote);
  process_run();
  signal(&done);
}

void loop1() { __asm volatile("wfe" ::: "memory"); }

void setup()
{
  process_init(NULL);
  uart0_open(UART_BAUD_9600);
  process_new(&process_type_sender, &sender);
  process_new(&process_type_sink, &local);
  process_run();
  wait_for(&ready);
  ok = ipc_bind(&samples, &sender.base);
  ok &= ipc_subscribe(&sender.base, &local.base, IPC_ALL);
  ok &= ipc_subscribe(&sender.base, &remote.base, IPC_ALL);
  ok &= ipc_subscribe(&sender.base, &observer.base, IPC_DIRECT);
  ok &= ipc_send(&sender.base, &values[0]).accepted == 1;
  ok &= ipc_send(&sender.base, &values[0]).rejected == 1;
  ok &= ipc_publish(&samples, &values[0]) == IPC_PUBLISHED;
  ok &= ipc_publish(&samples, &values[1]) == IPC_PUBLISHED;
  ok &= ipc_publish(&samples, &values[2]) == IPC_WOULD_BLOCK;
  sent = 2;
  signal(&go);
  while (local.count < 64 || !done) process_run();
  wait_for(&done);
  ok &= sent == 64 && local.count == 64 && !local.bad && remote_ok;
  ok &= ipc_subscriber(&sender.base, 0, NULL) == &local.base;
  ok &= !ipc_subscriber(&sender.base, 1, NULL);
  for (uint8_t i = 0; i < 3; ++i) ok &= !ipc_in_use(&samples, &values[i]);
  const char *s = ok ? "PASS\n<DONE>" : "FAIL\n<DONE>";
  while (*s) {
    while (!uart0_tx_is_available()) {}
    uart0_tx_write8(*s++);
  }
}
void loop() {}
