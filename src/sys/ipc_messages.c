#include "ipc_messages.h"

#if IPC_MESSAGES_ENABLED

/* Serialize table and ring access across cores. Neither process_poll
 * nor process_post calls a process inline. */
static bool live(const struct process *p)
{
  return p && p->state != PROCESS_STATE_NONE && p->state != PROCESS_STATE_EXITING;
}

#if IPC_CONF_ROUTES
typedef struct {
  struct process *producer, *reader;
} route_t;

static route_t routes[IPC_CONF_ROUTES];

static route_t *route(struct process *producer, struct process *reader)
{
  for (uint8_t i = 0; i < IPC_CONF_ROUTES; ++i)
    if (routes[i].producer == producer && routes[i].reader == reader)
      return &routes[i];
  return NULL;
}

ipc_send_result_t ipc_send(struct process *producer, const ipc_msg_t *m)
{
  ipc_send_result_t result = {0, 0};
  if (!producer) return result;
  CC_ATOMIC_SHARED() {
    bool valid = live(producer) && m && m->argc <= IPC_MSG_MAX_ARGS;
    for (uint8_t i = 0; i < IPC_CONF_ROUTES; ++i) {
      if (routes[i].producer != producer) continue;
      struct process *p = routes[i].reader;
      if (valid && p->state != PROCESS_STATE_PAUSED &&
          process_post(p, PROCESS_EVENT_MSG, (void *)m))
        ++result.accepted;
      else
        ++result.rejected;
    }
  }
  return result;
}
#endif

#if IPC_CONF_CHANNELS
static ipc_channel_t *channels[IPC_CONF_CHANNELS];

static ipc_channel_t *source(struct process *p)
{
  for (uint8_t i = 0; i < IPC_CONF_CHANNELS; ++i)
    if (channels[i] && channels[i]->producer == p) return channels[i];
  return NULL;
}

static uint8_t reader_index(ipc_channel_t *ch, struct process *p)
{
  for (uint8_t i = 0; i < IPC_CONF_SUBSCRIBERS; ++i)
    if (ch->reader[i] == p) return i;
  return IPC_CONF_SUBSCRIBERS;
}

bool ipc_bind(ipc_channel_t *ch, struct process *p)
{
  CC_ATOMIC_SHARED() {
    if (!ch || !ch->ring.depth || !ch->ring.slots || !live(p) ||
        ch->producer || ch->ring.readers || source(p))
      return false;
    for (uint8_t i = 0; i < IPC_CONF_CHANNELS; ++i) {
      if (!channels[i]) {
        channels[i] = ch;
        ch->producer = p;
        return true;
      }
    }
  }
  return false;
}

static void wake_producer(ipc_channel_t *ch)
{
  if (ch->waiting && !ipc_ring_full(&ch->ring)) {
    ch->waiting = false;
    process_poll(ch->producer);
  }
}

static bool detach(ipc_channel_t *ch, struct process *p, bool finished)
{
  uint8_t i = reader_index(ch, p);
  if (i == IPC_CONF_SUBSCRIBERS || !ipc_ring_remove(&ch->ring, 1u << i, finished))
    return false;
  ch->reader[i] = NULL;
#if IPC_CONF_BROKER
  if (ch->topics) ch->topics->remaining &= ~(1u << i);
#endif
  wake_producer(ch);
  return true;
}

ipc_result_t ipc_publish(ipc_channel_t *ch, const ipc_msg_t *m)
{
  CC_ATOMIC_SHARED() {
    if (!ch || !live(ch->producer)) return IPC_INVALID;
#if IPC_CONF_BROKER
    if (ch->topics) return IPC_INVALID; /* only the broker forwards loans */
#endif
    ipc_result_t result = ipc_ring_publish(&ch->ring, m);
    if (result == IPC_WOULD_BLOCK) ch->waiting = true;
    if (result == IPC_PUBLISHED) {
      for (uint8_t i = 0; i < IPC_CONF_SUBSCRIBERS; ++i)
        if (ch->reader[i]) process_poll(ch->reader[i]);
    }
    return result;
  }
  return IPC_INVALID;
}

bool ipc_in_use(ipc_channel_t *ch, const ipc_msg_t *m)
{
  CC_ATOMIC_SHARED() {
    return ch && ipc_ring_in_use(&ch->ring, m);
  }
  return false;
}

bool ipc_receive(ipc_delivery_t *d)
{
  struct process *p = PROCESS_CURRENT();
  if (!p || !d || d->message || d->next >= IPC_CONF_CHANNELS) return false;
  CC_ATOMIC_SHARED() {
    for (uint8_t n = IPC_CONF_CHANNELS; n; --n) {
      ipc_channel_t *ch = channels[d->next];
      if (++d->next == IPC_CONF_CHANNELS) d->next = 0;
      if (!ch || !live(ch->producer)) continue;
      uint8_t i = reader_index(ch, p);
      if (i == IPC_CONF_SUBSCRIBERS) continue;
      d->message = ipc_ring_receive(&ch->ring, 1u << i);
      if (d->message) {
        d->channel = ch;
        return true;
      }
    }
  }
  return false;
}

static bool more(struct process *p)
{
  for (uint8_t n = 0; n < IPC_CONF_CHANNELS; ++n) {
    ipc_channel_t *ch = channels[n];
    if (!ch || !ch->producer) continue;
    uint8_t i = reader_index(ch, p);
    if (i != IPC_CONF_SUBSCRIBERS && ipc_ring_first(&ch->ring, 1u << i))
      return true;
  }
  return false;
}

bool ipc_release(ipc_delivery_t *d)
{
  struct process *p = PROCESS_CURRENT();
  if (!p || !d || !d->message || !d->channel) return false;
  CC_ATOMIC_SHARED() {
    ipc_channel_t *ch = d->channel;
    uint8_t i = reader_index(ch, p);
    if (i == IPC_CONF_SUBSCRIBERS || !ipc_ring_release(&ch->ring, 1u << i, d->message))
      return false;
    d->message = NULL;
    d->channel = NULL;
    if (!ch->producer) {
      detach(ch, p, true);
      if (!ch->ring.readers)
        for (uint8_t n = 0; n < IPC_CONF_CHANNELS; ++n)
          if (channels[n] == ch) channels[n] = NULL;
    } else {
      wake_producer(ch);
    }
    if (more(p)) process_poll(p);
    return true;
  }
  return false;
}

/* Cancel unread work on producer exit. Already borrowed data must
 * survive until the reader releases it or finishes its own cleanup. */
static void close_channel(ipc_channel_t *ch)
{
  ipc_ring_t *r = &ch->ring;
  ch->producer = NULL;
  ch->waiting = false;
  r->readers = r->latest = r->drop = 0;
  for (uint8_t i = 0; i < r->depth; ++i) {
    r->slots[i].pending = r->slots[i].held;
    r->readers |= r->slots[i].held;
  }
  for (uint8_t i = 0; i < IPC_CONF_SUBSCRIBERS; ++i)
    if (!(r->readers & (1u << i))) ch->reader[i] = NULL;
}

#endif /* IPC_CONF_CHANNELS */

#if IPC_CONF_BROKER
bool ipc_subscribe_topic(struct process *broker, struct process *p, uint8_t topic)
{
  CC_ATOMIC_SHARED() {
    if (!live(broker) || !live(p) || p == broker) return false;
#if IPC_CONF_ROUTES
    if (route(broker, p)) return false;
#endif
    ipc_channel_t *ch = source(broker);
    ipc_channel_t *other = source(p);
    if (!ch || !ch->topics || (other && other->topics) ||
        reader_index(ch, p) != IPC_CONF_SUBSCRIBERS) return false;
    uint8_t i = reader_index(ch, NULL);
    if (i == IPC_CONF_SUBSCRIBERS || !ipc_ring_add(&ch->ring, 1u << i, IPC_ALL))
      return false;
    ch->reader[i] = p;
    ch->topics->topic[i] = topic;
    return true;
  }
  return false;
}

bool ipc_get_topic(struct process *broker, struct process *reader, uint8_t *topic)
{
  if (!broker || !reader || !topic) return false;
  CC_ATOMIC_SHARED() {
    ipc_channel_t *ch = source(broker);
    if (!ch || !ch->topics) return false;
    uint8_t i = reader_index(ch, reader);
    if (i == IPC_CONF_SUBSCRIBERS) return false;
    *topic = ch->topics->topic[i];
    return true;
  }
  return false;
}
#endif

bool ipc_subscribe(struct process *producer, struct process *p, ipc_policy_t policy)
{
  CC_ATOMIC_SHARED() {
    if (!live(producer) || !live(p) || p == producer) return false;
#if IPC_CONF_ROUTES
    if (route(producer, p)) return false;
#endif
#if IPC_CONF_CHANNELS
    ipc_channel_t *ch = source(producer);
    if (ch && reader_index(ch, p) != IPC_CONF_SUBSCRIBERS) return false;
#if IPC_CONF_BROKER
    if (ch && ch->topics) return false;
#endif
#endif
#if IPC_CONF_ROUTES
    if (policy == IPC_DIRECT) {
      route_t *slot = route(NULL, NULL);
      if (!slot) return false;
      *slot = (route_t){producer, p};
      return true;
    }
#endif
#if IPC_CONF_CHANNELS
    if (!ch) return false;
    uint8_t i = reader_index(ch, NULL);
    if (i == IPC_CONF_SUBSCRIBERS || !ipc_ring_add(&ch->ring, 1u << i, policy))
      return false;
    ch->reader[i] = p;
    return true;
#endif
  }
  return false;
}

bool ipc_unsubscribe(struct process *producer, struct process *reader)
{
  if (!producer || !reader) return false;
  CC_ATOMIC_SHARED() {
#if IPC_CONF_ROUTES
    route_t *slot = route(producer, reader);
    if (slot) {
      *slot = (route_t){NULL, NULL};
      return true;
    }
#endif
#if IPC_CONF_CHANNELS
    ipc_channel_t *ch = source(producer);
    return ch && detach(ch, reader, false);
#endif
  }
  return false;
}

struct process *ipc_subscriber(struct process *producer, uint8_t index, ipc_policy_t *policy)
{
  if (!producer) return NULL;
  CC_ATOMIC_SHARED() {
#if IPC_CONF_CHANNELS
    ipc_channel_t *ch = source(producer);
    if (ch) {
      for (uint8_t i = 0; i < IPC_CONF_SUBSCRIBERS; ++i) {
        if (!ch->reader[i] || index--) continue;
        uint8_t bit = 1u << i;
        if (policy)
          *policy = (ch->ring.latest & bit) ? IPC_LATEST :
                    (ch->ring.drop & bit) ? IPC_DROP : IPC_ALL;
        return ch->reader[i];
      }
    }
#endif
#if IPC_CONF_ROUTES
    for (uint8_t i = 0; i < IPC_CONF_ROUTES; ++i) {
      if (routes[i].producer != producer || index--) continue;
      if (policy) *policy = IPC_DIRECT;
      return routes[i].reader;
    }
#endif
  }
  return NULL;
}

void ipc_process_exit(struct process *p)
{
  CC_ATOMIC_SHARED() {
#if IPC_CONF_ROUTES
    for (uint8_t i = 0; i < IPC_CONF_ROUTES; ++i)
      if (routes[i].producer == p || routes[i].reader == p)
        routes[i] = (route_t){NULL, NULL};
#endif
#if IPC_CONF_CHANNELS
    for (uint8_t i = 0; i < IPC_CONF_CHANNELS; ++i) {
      ipc_channel_t *ch = channels[i];
      if (!ch) continue;
      if (ch->producer == p) close_channel(ch);
      else detach(ch, p, true);
      if (!ch->producer && !ch->ring.readers) channels[i] = NULL;
    }
#endif
  }
}

#endif /* IPC_MESSAGES_ENABLED */
