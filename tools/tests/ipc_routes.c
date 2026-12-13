/* Direct posts share the normal event queue. A failed post does not
 * roll back an earlier one or accidentally broadcast a message. */
#include <assert.h>
#include <sys/ipc_messages.h>

static char text[] = "21\xc2\xb0";
static const ipc_msg_t sample = {1, 1, {text}};
PROCESS_DEFINE(endpoint, "endpoint", 2, uint8_t count;);
static process_endpoint_t src, a, b, c, other;

PROCESS_THREAD(endpoint, ev, data)
{
  if (ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
  if (ev == PROCESS_EVENT_MSG) {
    assert(data == &sample && ((const ipc_msg_t *)data)->argv[0] == text);
    ++PROCESS_SELF(endpoint)->count;
  }
  return PT_WAITING;
}

static struct process *start(process_endpoint_t *p)
{
  assert(process_new(&process_type_endpoint, p) == &p->base);
  return &p->base;
}

static void drain(void)
{
  for (int i = 0; i < 10 && !process_is_idle(); ++i) process_run();
  assert(process_is_idle());
}

static void send_to(unsigned accepted, unsigned rejected)
{
  ipc_send_result_t r = ipc_send(&src.base, &sample);
  assert(r.accepted == accepted && r.rejected == rejected);
}

int main(void)
{
  process_init(NULL);
  struct process *s = start(&src), *x = start(&a), *y = start(&b), *z = start(&c);
  struct process *w = start(&other);
  send_to(0, 0);
  assert(!ipc_subscribe(s, NULL, IPC_DIRECT) && !ipc_subscribe(s, s, IPC_DIRECT));
  assert(!ipc_subscribe(s, x, IPC_ALL));
  assert(ipc_subscribe(s, x, IPC_DIRECT));
  assert(!ipc_subscribe(s, x, IPC_DIRECT));
  assert(ipc_subscribe(s, y, IPC_DIRECT) && ipc_subscribe(s, z, IPC_DIRECT));
  assert(!ipc_subscribe(w, x, IPC_DIRECT));
  assert(!ipc_unsubscribe(w, x));
  ipc_policy_t policy;
  assert(ipc_subscriber(s, 1, &policy) == y && policy == IPC_DIRECT);
  assert(!ipc_subscriber(s, 3, NULL));
  assert(ipc_send(s, NULL).rejected == 3);

#if PROCESS_CONF_EVENT_INBOX
  for (unsigned i = 0; i < 3; ++i)
    assert(process_post(ipc_subscriber(s, i, NULL), EVENT_INTERVAL, NULL));
#endif
  /* Two usable global slots, no room left in any private inbox. */
  send_to(2, 1);
  send_to(0, 3);
  assert(ipc_unsubscribe(s, x)); /* accepted mail still belongs to x */
  drain();
  assert(a.count == 1 && b.count == 1 && !c.count && !other.count);
  assert(process_pause(y));
  send_to(1, 1);
  assert(process_resume(y));
  drain();
  assert(b.count == 1 && c.count == 1);

#if IPC_CONF_CHANNELS
  IPC_CHANNEL(shared, 1);
  assert(ipc_bind(&shared, s));
  assert(!ipc_subscribe(s, y, IPC_ALL));
  assert(ipc_subscribe(s, x, IPC_LATEST));
  assert(!ipc_subscribe(s, x, IPC_DIRECT));
  assert(ipc_subscriber(s, 0, &policy) == x && policy == IPC_LATEST);
  assert(ipc_subscriber(s, 1, &policy) == y && policy == IPC_DIRECT);
  assert(ipc_unsubscribe(s, x));
#endif
  send_to(2, 0);
  process_destroy(y);
  drain();
  assert(b.count == 1 && c.count == 2);
  assert(start(&b) == y);
  send_to(1, 0);
  drain();
  assert(!b.count && c.count == 3);
  send_to(1, 0);
  process_destroy(s);
  drain();
  assert(c.count == 4); /* immutable payload outlives its sender */
  assert(start(&src) == s);
  assert(!ipc_subscriber(s, 0, NULL));
  send_to(0, 0);
  assert(ipc_subscribe(w, x, IPC_DIRECT));
  assert(ipc_subscribe(w, y, IPC_DIRECT));
  assert(ipc_subscribe(w, z, IPC_DIRECT));
  return 0;
}
