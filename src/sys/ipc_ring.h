// Shared message references. Callers serialize access and arrange wakeups.
#ifndef PROTODUINO_IPC_RING_H
#define PROTODUINO_IPC_RING_H

#include "ipc.h"

typedef enum {
  IPC_ALL,     /* keep unread messages, apply backpressure on wrap */
  IPC_LATEST,  /* replace all unread messages on each publication */
  IPC_DROP,    /* keep a FIFO, lose the oldest unread entry on wrap */
  IPC_DIRECT   /* scheduler route only, rejected by the ring */
} ipc_policy_t;

typedef enum {
  IPC_INVALID, IPC_PUBLISHED, IPC_NO_READERS, IPC_WOULD_BLOCK
} ipc_result_t;

typedef struct {
  const ipc_msg_t *message;
  uint8_t pending; /* includes loans */
  uint8_t held;    /* never evict a loan, even for lossy readers */
} ipc_slot_t;

typedef struct {
  ipc_slot_t *slots;
  uint8_t depth, write;
  uint8_t readers, latest, drop;
} ipc_ring_t;

/* Use at file scope. The zero-filled slots stay in BSS. */
#define IPC_RING_STORAGE(name, count) \
  static ipc_slot_t name##_slots[((count) > 0 && (count) <= 255) ? (count) : -1]
#define IPC_RING_INIT(name) \
  { name##_slots, sizeof(name##_slots) / sizeof(ipc_slot_t), 0, 0, 0, 0 }
#define IPC_RING(name, count) \
  IPC_RING_STORAGE(name, count); \
  static ipc_ring_t name = IPC_RING_INIT(name)

/* One bit identifies a reader. Late subscribers see future messages only. */
static inline bool ipc_ring_add(ipc_ring_t *r, uint8_t bit, ipc_policy_t policy)
{
  if (!bit || (bit & (bit - 1)) || (r->readers & bit) ||
      (policy != IPC_ALL && policy != IPC_LATEST && policy != IPC_DROP))
    return false;
  r->readers |= bit;
  if (policy == IPC_LATEST) r->latest |= bit;
  if (policy == IPC_DROP) r->drop |= bit;
  return true;
}

/* The oldest pending entry is also the only one this reader can hold.
 * Walking from the next write position keeps wrap independent of depth. */
static inline ipc_slot_t *ipc_ring_first(ipc_ring_t *r, uint8_t bit)
{
  uint8_t i = r->write;
  for (uint8_t n = r->depth; n; --n) {
    if (r->slots[i].pending & bit) return &r->slots[i];
    if (++i == r->depth) i = 0;
  }
  return NULL;
}

/* Cancel unread work. Only a reader that has finished using its loan
 * may pass finished=true (e.g. after final process cleanup). */
static inline bool ipc_ring_remove(ipc_ring_t *r, uint8_t bit, bool finished)
{
  if (!(r->readers & bit) || (bit & (bit - 1))) return false;
  if (!finished) {
    ipc_slot_t *first = ipc_ring_first(r, bit);
    if (first && (first->held & bit)) return false;
  }
  r->readers &= ~bit;
  r->latest &= ~bit;
  r->drop &= ~bit;
  for (uint8_t i = 0; i < r->depth; ++i) {
    r->slots[i].pending &= ~bit;
    r->slots[i].held &= ~bit;
  }
  return true;
}

static inline bool ipc_ring_full(const ipc_ring_t *r)
{
  const ipc_slot_t *s = &r->slots[r->write];
  return s->held || (s->pending & ~(r->latest | r->drop));
}

static inline ipc_result_t ipc_ring_publish(ipc_ring_t *r, const ipc_msg_t *m)
{
  if (!m || m->argc > IPC_MSG_MAX_ARGS) return IPC_INVALID;
  if (!r->readers) return IPC_NO_READERS;
  if (ipc_ring_full(r)) return IPC_WOULD_BLOCK; /* no partial delivery */
  if (r->latest) {
    for (uint8_t i = 0; i < r->depth; ++i) {
      ipc_slot_t *s = &r->slots[i];
      s->pending &= ~r->latest | s->held;
    }
  }
  ipc_slot_t *s = &r->slots[r->write];
  s->message = m;
  s->pending = r->readers;
  if (++r->write == r->depth) r->write = 0;
  return IPC_PUBLISHED;
}

static inline const ipc_msg_t *ipc_ring_receive(ipc_ring_t *r, uint8_t bit)
{
  if (!(r->readers & bit) || (bit & (bit - 1))) return NULL;
  ipc_slot_t *s = ipc_ring_first(r, bit);
  if (!s || (s->held & bit)) return NULL;
  s->held |= bit;
  return s->message;
}

static inline bool ipc_ring_release(ipc_ring_t *r, uint8_t bit, const ipc_msg_t *m)
{
  if (!(r->readers & bit) || (bit & (bit - 1))) return false;
  ipc_slot_t *s = ipc_ring_first(r, bit);
  if (!s || !(s->held & bit) || s->message != m) return false;
  s->held &= ~bit;
  s->pending &= ~bit;
  return true;
}

/* Descriptors and everything they point to stay immutable until the last
 * reference goes away. The same descriptor can occur in multiple slots. */
static inline bool ipc_ring_in_use(const ipc_ring_t *r, const ipc_msg_t *m)
{
  for (uint8_t i = 0; i < r->depth; ++i)
    if (r->slots[i].pending && r->slots[i].message == m) return true;
  return false;
}

#endif
