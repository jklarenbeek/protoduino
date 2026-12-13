#ifndef PROTODUINO_MOD_BROKER_H
#define PROTODUINO_MOD_BROKER_H
#include <sys/ipc_messages.h>

#if IPC_CONF_BROKER
/* Use an ordinary channel for each input. A broker owns exactly one
 * upstream loan and a depth-one output channel. The reader mask is a
 * snapshot. Removing a reader also clears its undispatched bit. */
PROCESS_DEFINE(broker, "broker", 3,
  ipc_channel_t output;
  ipc_slot_t slot;
  ipc_topics_t targets;
  ipc_delivery_t input;
);

PROCESS_THREAD(broker, ev, data)
{
  process_broker_t *b = PROCESS_SELF(broker);
  (void)data;
  if (ev == PROCESS_EVENT_INIT) {
    b->output.ring.slots = &b->slot;
    b->output.ring.depth = 1;
    b->output.topics = &b->targets;
    return ipc_bind(&b->output, pt_process) ? PT_WAITING : PT_FINALIZED;
  }
  if (ev == PROCESS_EVENT_EXIT) {
    /* Readers can still release while the producer exits. Suppress every
     * undispatched delivery. Cleanup resumes once per scheduler pass. */
    CC_ATOMIC_SHARED() {
      b->targets.remaining = 0;
      b->slot.pending = b->slot.held;
      if (b->slot.held) return PT_WAITING;
    }
    if (b->input.message) ipc_release(&b->input);
    return PT_FINALIZED;
  }

  /* A broadcast in the event pass cannot spend a second delivery budget. */
  if (ev != PROCESS_EVENT_POLL) return PT_WAITING;
  bool fresh = !b->input.message;
  if (fresh && !ipc_receive(&b->input)) return PT_WAITING;
  bool active = false;
  CC_ATOMIC_SHARED() {
    if (fresh) {
      b->slot.message = b->input.message;
      for (uint8_t i = 0; i < IPC_CONF_SUBSCRIBERS; ++i)
        if (b->output.reader[i] && b->targets.topic[i] == b->input.message->type)
          b->targets.remaining |= 1u << i;
    }
    uint8_t budget = IPC_CONF_BROKER_BUDGET;
    for (uint8_t i = 0; b->targets.remaining && budget && i < IPC_CONF_SUBSCRIBERS; ++i) {
      uint8_t bit = 1u << i;
      if (!(b->targets.remaining & bit)) continue;
      b->targets.remaining &= ~bit;
      b->slot.pending |= bit;
      process_poll(b->output.reader[i]);
      --budget;
    }
    if (b->targets.remaining) process_poll(pt_process);
    /* Depth one with IPC_ALL wakes the broker on the last release. */
    active = b->slot.pending != 0;
    b->output.waiting = active;
  }
  if (!active) ipc_release(&b->input);
  return PT_WAITING;
}
#endif
#endif
