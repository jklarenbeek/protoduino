#include <assert.h>
#include <mod/broker.h>
static struct process device;
#define SHELL_CONF_DEVICE (&device)
#define SHELL_CONF_ECHO 0
#include <mod/shell.h>

IPC_CHANNEL(one, 1);
IPC_CHANNEL(two, 1);
PROCESS_INSTANCE(broker, router);
PROCESS_DEFINE(node, "node", 4,
  ipc_delivery_t loan;
  uint8_t count, type;
  bool hold;
);
PROCESS_INSTANCE(node, a);
PROCESS_INSTANCE(node, b);
PROCESS_INSTANCE(node, left);
PROCESS_INSTANCE(node, right);
PROCESS_INSTANCE(node, third);
SHELL_MODULES_BEGIN
  SHELL_MODULE(node, left)
SHELL_MODULES_END
static char text[] = "21°C";
static const ipc_msg_t x = {7, 1, {text}}, y = {8, 1, {text}}, other = {9, 0, {NULL}};
PROCESS_THREAD(node, ev, data)
{
  process_node_t *self = PROCESS_SELF(node);
  (void)data;
  if (ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
  if (ev == PROCESS_EVENT_POLL) {
    if (!self->loan.message && ipc_receive(&self->loan)) {
      ++self->count;
      self->type = self->loan.message->type;
      assert(self->loan.message->argv[0] == text);
    }
    if (!self->hold && self->loan.message) assert(ipc_release(&self->loan));
  }
  return PT_WAITING;
}
static void run(void) { for (int i = 0; i < 10; ++i) process_run(); }
static uint8_t command(const char *s)
{
  process_shell_t sh = {0};
  while (*s) { sh.byte = *s++; shell_key(&sh, &sh.base); }
  sh.byte = '\r';
  shell_key(&sh, &sh.base);
  return sh.list;
}
int main(void)
{
  process_init(NULL);
  assert(process_new(&process_type_broker, &router));
  process_node_t *nodes[] = {&left,&right,&third,&a,&b};
  for (int i = 0; i < 5; ++i) assert(process_new(&process_type_node, nodes[i]));
  run();
  assert(ipc_bind(&one, &a.base) && ipc_bind(&two, &b.base));
  assert(ipc_subscribe(&a.base, &router.base, IPC_ALL));
  assert(ipc_subscribe(&b.base, &router.base, IPC_ALL));
  assert(command("topic broker node 256") == SHELL_SAY_NO);
  assert(command("topic broker node 7") == SHELL_SAY_OK);
  assert(!ipc_subscribe_topic(&router.base, &left.base, 8));
  assert(!ipc_subscribe(&router.base, &right.base, IPC_ALL));
  assert(ipc_subscribe_topic(&router.base, &right.base, 7));
  assert(ipc_subscribe_topic(&router.base, &third.base, 8));
  assert(ipc_publish(&router.output, &x) == IPC_INVALID);
  right.hold = true;
  assert(ipc_publish(&one, &x) == IPC_PUBLISHED);
  assert(ipc_publish(&two, &y) == IPC_PUBLISHED);
  assert(process_post(NULL, EVENT_INTERVAL, NULL));
  process_run();
  assert(left.count == 1 && right.count == (IPC_CONF_BROKER_BUDGET > 1));
  run();
  assert(!third.count && right.loan.message == &x && ipc_in_use(&one, &x));
  assert(ipc_publish(&one, &other) == IPC_WOULD_BLOCK);
  assert(!ipc_unsubscribe(&router.base, &right.base));
  right.hold = false;
  process_poll(&right.base);
  run();
  assert(!ipc_in_use(&one, &x) && third.count == 1 && third.type == 8);
  assert(left.count == 1 && right.count == 1 && right.type == 7);
  assert(ipc_publish(&one, &other) == IPC_PUBLISHED);
  run();
  assert(!ipc_in_use(&one, &other) && third.count == 1 && right.count == 1);
  assert(ipc_publish(&one, &x) == IPC_PUBLISHED);
  process_run();
  assert(ipc_unsubscribe(&router.base, &right.base));
  assert(ipc_subscribe_topic(&router.base, &right.base, 8));
  run();
  assert(right.count == 1 + (IPC_CONF_BROKER_BUDGET > 1));
  left.hold = true;
  assert(ipc_publish(&one, &x) == IPC_PUBLISHED);
  run();
  assert(left.loan.message == &x);
  process_destroy(&a.base);
  process_destroy(&router.base);
  run();
  assert(ipc_in_use(&one, &x) && router.base.state == PROCESS_STATE_EXITING);
  process_destroy(&left.base);
  run();
  assert(!ipc_in_use(&one, &x) && !router.base.state);
  assert(process_new(&process_type_broker, &router));
  run();
  assert(router.output.producer == &router.base && !router.output.ring.readers);
  return 0;
}
