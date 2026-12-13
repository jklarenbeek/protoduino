/* Real scheduler. No ticks, no spare event slots required for a channel. */
#include <assert.h>
#include <sys/ipc_messages.h>

IPC_CHANNEL(first, 2);
IPC_CHANNEL(second, 1);
IPC_CHANNEL(extra, 1);
IPC_RING(outgoing, 1);
static char text[] = "hello \xf0\x9f\x8c\x8d";
static const ipc_msg_t a = {1, 1, {text}}, b = {2, 1, {text}}, c = {3, 1, {text}};

PROCESS_DEFINE(test, "test", 2,
  ipc_delivery_t loan;
  uint8_t seen[12], count, polls, events;
  bool hold, forward;
);
static process_test_t writer, other, slow, fast, listener, observer;

PROCESS_THREAD(test, ev, data)
{
  (void)data;
  process_test_t *self = PROCESS_SELF(test);
  if (ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
  if (ev == EVENT_INTERVAL) ++self->events;
  if (ev != PROCESS_EVENT_POLL) return PT_WAITING;
  ++self->polls;
  if (!self->loan.message && ipc_receive(&self->loan)) {
    assert(self->loan.message->argv[0] == text);
    assert(self->count < sizeof(self->seen));
    self->seen[self->count++] = self->loan.message->type;
    assert(!ipc_receive(&self->loan));
    if (self->forward)
      assert(ipc_ring_publish(&outgoing, self->loan.message) == IPC_PUBLISHED);
  }
  if (self->loan.message && !self->hold) {
    if (self->forward && ipc_ring_in_use(&outgoing, self->loan.message)) return PT_WAITING;
    assert(ipc_release(&self->loan));
    assert(!ipc_release(&self->loan));
  }
  return PT_WAITING;
}

static struct process *start(process_test_t *t)
{
  assert(process_new(&process_type_test, t) == &t->base);
  return &t->base;
}

int main(void)
{
  process_init(NULL);
  struct process *w = start(&writer), *v = start(&other);
  struct process *s = start(&slow), *f = start(&fast), *l = start(&listener);
  struct process *o = start(&observer);
  ipc_channel_t uninitialized = {0};
  assert(!ipc_bind(&uninitialized, w));
  assert(!ipc_subscribe(w, s, IPC_ALL));
  assert(ipc_bind(&first, w) && ipc_bind(&second, v));
  assert(!ipc_bind(&extra, o) && !ipc_bind(&first, o) && !ipc_bind(&extra, w));
  assert(ipc_publish(&first, &a) == IPC_NO_READERS);
  assert(!ipc_subscribe(w, w, IPC_ALL));
  assert(ipc_subscribe(w, s, IPC_ALL) && ipc_subscribe(w, f, IPC_LATEST));
  assert(!ipc_subscribe(w, s, IPC_DROP));
  assert(!ipc_subscribe(w, l, IPC_DROP)); /* two configured slots */
  ipc_policy_t policy;
  assert(ipc_subscriber(w, 1, &policy) == f && policy == IPC_LATEST);
  assert(!ipc_subscriber(w, 2, NULL));

  /* Publish before INIT, with the event queue saturated. */
  unsigned queued = 0;
  while (process_post(o, EVENT_INTERVAL, NULL)) ++queued;
  assert(queued > 1);
  assert(ipc_publish(&first, &a) == IPC_PUBLISHED);
  assert(ipc_publish(&first, &b) == IPC_PUBLISHED);
  assert(ipc_publish(&first, &c) == IPC_WOULD_BLOCK);
  process_run();
  assert(!fast.count && !slow.count && observer.events == 1);
  assert(process_pause(s));
  process_run();
  assert(fast.count == 1 && fast.seen[0] == 2 && !slow.count && observer.events == 2);
  assert(ipc_in_use(&first, &a) && !writer.polls);
  assert(process_resume(s));
  process_run();
  assert(slow.count == 1 && slow.seen[0] == 1 && !ipc_in_use(&first, &a));
  process_run();
  assert(slow.count == 2 && slow.seen[1] == 2 && writer.polls == 1);
  while (observer.events < queued) process_run();
  assert(process_is_idle());

  /* A held slot survives subscriber removal attempts, then finalization
   * releases it, wakes the blocked writer and permits address reuse. */
  slow.hold = true;
  assert(ipc_publish(&first, &a) == IPC_PUBLISHED);
  process_run();
  assert(slow.loan.message == &a && !ipc_unsubscribe(w, s));
  assert(!ipc_release(&slow.loan));
  assert(ipc_publish(&first, &b) == IPC_PUBLISHED);
  assert(ipc_publish(&first, &c) == IPC_WOULD_BLOCK);
  process_destroy(s);
  process_run();
  assert(s->state == PROCESS_STATE_NONE && !ipc_in_use(&first, &a));
  assert(start(&slow) == s);
  process_run();
  assert(writer.polls == 2 && ipc_subscriber(w, 0, NULL) == f);
  assert(ipc_publish(&first, &c) == IPC_PUBLISHED);
  process_run();
  assert(!slow.count && !slow.polls);
  assert(ipc_unsubscribe(w, f) && !ipc_unsubscribe(w, f));

  /* Multiple independent sources, one coalesced poll, round-robin. */
  assert(ipc_subscribe(w, l, IPC_ALL) && ipc_subscribe(v, l, IPC_ALL));
  assert(ipc_publish(&first, &a) == IPC_PUBLISHED);
  assert(ipc_publish(&first, &b) == IPC_PUBLISHED);
  assert(ipc_publish(&second, &c) == IPC_PUBLISHED);
  for (unsigned i = 1; i <= 3; ++i) {
    process_run();
    assert(listener.count == i);
  }
  assert(listener.seen[0] == 1 && listener.seen[1] == 3 && listener.seen[2] == 2);
  assert(process_is_idle());

  /* Source goes away during a loan. Unread work is cancelled immediately.
   * Keep storage pinned until the reader returns the reference. */
  listener.hold = true;
  assert(ipc_publish(&first, &a) == IPC_PUBLISHED);
  assert(ipc_publish(&first, &b) == IPC_PUBLISHED);
  process_run();
  process_destroy(w);
  process_run();
  assert(ipc_in_use(&first, &a) && !ipc_in_use(&first, &b));
  assert(!ipc_subscriber(w, 0, NULL));
  assert(ipc_publish(&first, &c) == IPC_INVALID);
  assert(start(&writer) == w && !ipc_bind(&first, w));
  listener.hold = false;
  process_poll(l);
  process_run();
  assert(!ipc_in_use(&first, &a) && ipc_bind(&first, w));
  assert(ipc_publish(&first, &a) == IPC_NO_READERS);
  assert(ipc_subscribe(w, l, IPC_ALL));
  assert(ipc_publish(&first, &a) == IPC_PUBLISHED);
  assert(ipc_publish(&first, &b) == IPC_PUBLISHED);
  assert(ipc_publish(&first, &c) == IPC_WOULD_BLOCK);
  assert(ipc_unsubscribe(w, l));
  process_run();
  assert(writer.polls == 1 && !ipc_in_use(&first, &a) && !ipc_in_use(&first, &b));
  assert(process_is_idle());

  /* A future broker can forward a loan into a separate ring. The
   * single-slot upstream channel stays pinned until both readers finish. */
  assert(ipc_ring_add(&outgoing, 1, IPC_ALL) && ipc_ring_add(&outgoing, 2, IPC_LATEST));
  listener.forward = true;
  assert(ipc_publish(&second, &a) == IPC_PUBLISHED);
  process_run();
  assert(ipc_ring_receive(&outgoing, 1) == &a);
  assert(ipc_ring_receive(&outgoing, 2) == &a);
  assert(ipc_ring_release(&outgoing, 1, &a));
  process_poll(l);
  process_run();
  assert(ipc_publish(&second, &b) == IPC_WOULD_BLOCK);
  assert(ipc_ring_release(&outgoing, 2, &a));
  process_poll(l);
  process_run();
  assert(!ipc_in_use(&second, &a));
  process_run();
  assert(other.polls == 1 && process_is_idle());
  return 0;
}
