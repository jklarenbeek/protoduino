// file: ./src/sys/process.c
/*
 * process.c  –  protoduino cooperative process scheduler implementation
 *
 * Matches process.h design spec v2.0.  All storage is static; no malloc.
 * Targets AVR (atmega328p / mega class: 2 KB SRAM) but compiles clean on
 * any C99 toolchain.
 *
 * Internal organisation
 * ─────────────────────
 *   §A  Private types & static storage
 *   §B  Ring-buffer queue helpers  (no-lock; callers use CC_ATOMIC_RESTORE)
 *   §C  Per-process inbox helpers  (PROCESS_CONF_EVENT_INBOX)
 *   §D  process_unlink             (remove from scheduler list)
 *   §E  call_process               (single-process dispatch + lifecycle)
 *   §F  do_poll / do_event         (scheduler tick helpers)
 *   §G  Public API
 *   §H  Structured logging
 *   §I  IPC wake callback
 */

#include "process.h"
#include "ipc.h"
#if IPC_MESSAGES_ENABLED
#include "ipc_messages.h"
#endif

/* ================================================================== */
/* §A  Private types & static storage                                  */
/* ================================================================== */

/* The indices are bytes. In particular, compaction must be able to
 * step back from zero to N - 1 without truncating to zero again. */
#define CHECK_RING_SIZE(n) _Static_assert((n) > 0 && (n) <= 256, #n " must be 1..256")
CHECK_RING_SIZE(PROCESS_CONF_EVENT_QUEUE_SIZE);
#if PROCESS_CONF_EVENT_INBOX
CHECK_RING_SIZE(PROCESS_CONF_INBOX_SIZE);
#endif
#if PROCESS_CONF_CORES > 1
CHECK_RING_SIZE(PROCESS_CONF_MAILBOX_SIZE);
#endif
#undef CHECK_RING_SIZE

/** Internal event entry stored in the ring buffer. */
struct process_event_entry {
  struct process  *dest; /**< NULL ⟹ broadcast to all active processes */
  process_event_t  ev;
  process_data_t   data;
};

/* Global ring event queue ----------------------------------------- */
/*
 * Standard "write-at-head, read-from-tail" ring buffer.
 *   empty : head == tail
 *   full  : (head + 1) % N == tail
 *   capacity : N - 1 usable slots
 *
 * event_head is the NEXT slot to write (not the last written).
 * event_tail is the NEXT slot to read.
 */
#if PROCESS_CONF_CORES > 1
/* One scheduler per core: what follows, for each core, picked by the core
 * that runs the code. The names below stand for the fields of this core. */
struct process_core {
  struct process_event_entry events_[PROCESS_CONF_EVENT_QUEUE_SIZE];
  volatile process_num_events_t event_head_;
  process_num_events_t       event_tail_;
  struct process            *process_list_;
  volatile uint8_t           poll_requested_;
  volatile uint8_t           overflow_;
  struct process            *process_error_logger_;
  struct error_info          error_pool_[PROCESS_CONF_ERROR_POOL_SIZE];
  uint8_t                    error_pool_idx_;
};
static struct process_core process_cores[PROCESS_CONF_CORES];
struct process *process_current_core[PROCESS_CONF_CORES];
#define events               (process_cores[PROCESS_CORE()].events_)
#define event_head           (process_cores[PROCESS_CORE()].event_head_)
#define event_tail           (process_cores[PROCESS_CORE()].event_tail_)
#define process_list         (process_cores[PROCESS_CORE()].process_list_)
#define poll_requested       (process_cores[PROCESS_CORE()].poll_requested_)
#define process_error_logger (process_cores[PROCESS_CORE()].process_error_logger_)
#define error_pool           (process_cores[PROCESS_CORE()].error_pool_)
#define error_pool_idx       (process_cores[PROCESS_CORE()].error_pool_idx_)

/* Each mailbox has one producer (including that core's ISRs) and one
 * consumer. The producer announces a destination before checking that it
 * still accepts mail. Unlink can then retire the address without taking
 * a lock in an interrupt or waiting for the other core to run its loop. */
struct process_mail {
  struct process  *dest;
  process_event_t  ev;
  uint8_t          op;   /* PROCESS_MAIL_*: what to do with dest     */
  process_data_t   data; /* of the event, or the pipe of a connection */
};
struct mailbox {
  struct process_mail slot[PROCESS_CONF_MAILBOX_SIZE];
  struct process *volatile publishing;
  volatile uint8_t head; /* written by the sending core   */
  volatile uint8_t tail; /* written by the receiving core */
};

/* No core sends itself mail. Keep just the two directions on RP2. */
static inline struct mailbox *mailbox_for(uint8_t from, uint8_t to)
{
  static struct mailbox boxes[PROCESS_CONF_CORES][PROCESS_CONF_CORES - 1];
#if PROCESS_CONF_CORES == 2
  (void)from;
  return &boxes[to][0];
#else
  return &boxes[to][from < to ? from : from - 1u];
#endif
}
#else
static struct process_event_entry events[PROCESS_CONF_EVENT_QUEUE_SIZE];
static volatile process_num_events_t event_head = 0; /* next write position */
static process_num_events_t event_tail = 0; /* next read  position */

/* Process list – sorted by prio; lower numeric = higher priority ---- */
static struct process *process_list = NULL;
/* The process whose thread is running; NULL outside call_process(). */
struct process *process_current = NULL;

/* Starts, polls and cleanup share a priority pass. */
static volatile uint8_t poll_requested = 0;

/* Optional structured-log sink ------------------------------------ */
static struct process *process_error_logger = NULL;

/* Rotating pool of error_info records ----------------------------- */
static struct error_info error_pool[PROCESS_CONF_ERROR_POOL_SIZE];
static uint8_t           error_pool_idx = 0;
#endif

/* ================================================================== */
/* §B  Ring-buffer helpers  (non-atomic; caller holds atomic context)  */
/* ================================================================== */

/* A mask for powers of two. In particular, avoid a 16-bit divide in
 * interrupt context for the three-entry ring on a small AVR. */
static inline process_num_events_t event_next(process_num_events_t i)
{
  if ((PROCESS_CONF_EVENT_QUEUE_SIZE & (PROCESS_CONF_EVENT_QUEUE_SIZE - 1)) == 0)
    return (i + 1u) & (PROCESS_CONF_EVENT_QUEUE_SIZE - 1);
  return ++i == (process_num_events_t)PROCESS_CONF_EVENT_QUEUE_SIZE ? 0 : i;
}

/**
 * Enqueue one event.  Returns 1 on success, 0 if the ring is full.
 * Caller MUST execute inside CC_ATOMIC_RESTORE() to be ISR-safe.
 *
 * Writes to events[event_head] then advances event_head.
 * Full condition: (event_head + 1) % N == event_tail.
 */
static int enqueue_event_nolock(struct process    *dest,
                                 process_event_t   ev,
                                 process_data_t    data)
{
  process_num_events_t head = event_head;
  process_num_events_t next = event_next(head);
  if (next == event_tail)
    return 0; /* full */

  events[head].dest = dest;
  events[head].ev   = ev;
  events[head].data = data;
  event_head = next;
  return 1;
}

#if PROCESS_CONF_CORES > 1
/* Only the owning scheduler changes state, local poll and pipe fields. */
#define PROCESS_MAIL_EVENT   0 /* ev and data                            */
#define PROCESS_MAIL_POLL    1
#define PROCESS_MAIL_DESTROY 2
#define PROCESS_MAIL_PAUSE   3
#define PROCESS_MAIL_RESUME  4
#define PROCESS_MAIL_PIPEIN  5 /* data: the pipe it reads from now       */
#define PROCESS_MAIL_PIPEOUT 6 /* data: the pipe it writes to now        */
#define PROCESS_MAIL_UNPIPE  7 /* it writes to no pipe                   */

/* Keep one copy of each enqueue path. Inlining both under -O3 duplicates
 * mailbox and inbox handling in the ISR, logging and pipe wake paths. */
static CC_NO_INLINE int process_mail_op(uint8_t to, struct process *p, uint8_t op,
                                        process_event_t ev, process_data_t data)
{
  uint8_t from = PROCESS_CORE();
  if (to >= PROCESS_CONF_CORES || from == to)
    return 0;
  struct mailbox *box = mailbox_for(from, to);
  int ok = 0;

  CC_ATOMIC_RESTORE() {
    box->publishing = p;
    CC_MEMORY_BARRIER(); /* announce before checking admission */
    if (p->core == to && p->state != PROCESS_STATE_NONE && p->state != PROCESS_STATE_EXITING) {
      uint8_t head = box->head;
      uint8_t next = (uint8_t)((head + 1u) % PROCESS_CONF_MAILBOX_SIZE);
      if (next != box->tail) {
        CC_MEMORY_BARRIER(); /* the receiver has released this slot */
        box->slot[head] = (struct process_mail){ p, ev, op, data };
        CC_MEMORY_BARRIER();
        box->head = next;
        ok = 1;
      } else if (op == PROCESS_MAIL_POLL || op == PROCESS_MAIL_DESTROY) {
        /* These requests coalesce. Separate bytes avoid a read/modify/write
         * across cores. No counter can wrap or poll a replacement process. */
        if (op == PROCESS_MAIL_POLL)
          p->remote_poll = 1;
        else
          p->remote_destroy = 1;
        CC_MEMORY_BARRIER();
        process_cores[to].overflow_ = 1;
        ok = 1;
      }
    }
    CC_MEMORY_BARRIER(); /* commit before releasing the destination */
    box->publishing = NULL;
  }
  if (ok)
    PROCESS_CONF_WAKE();
  return ok;
}

/* The owner has closed admission (EXITING). If a producer could still
 * publish to p, try again next turn. Otherwise cancel every operation
 * addressed to this instance, even behind an event blocked by a full
 * local queue. Leave other mail in FIFO order and the producer's head
 * untouched. The scan is interruptible and bounded by the snapshot. */
static int retire_mail(struct process *p)
{
  uint8_t to = PROCESS_CORE();
  CC_MEMORY_BARRIER();
  for (uint8_t from = 0; from < PROCESS_CONF_CORES; ++from) {
    if (from == to)
      continue;
    struct mailbox *box = mailbox_for(from, to);
    if (box->publishing == p)
      return 0;
    CC_MEMORY_BARRIER();
    uint8_t head = box->head;
    CC_MEMORY_BARRIER();
    for (uint8_t i = box->tail; i != head; i = (uint8_t)((i + 1u) % PROCESS_CONF_MAILBOX_SIZE))
      if (box->slot[i].dest == p)
        box->slot[i].dest = NULL;
  }
  return 1;
}

static inline int process_mail(uint8_t to, struct process *p, process_event_t ev, process_data_t data)
{
  return process_mail_op(to, p, PROCESS_MAIL_EVENT, ev, data);
}

static int process_post_here(struct process *p, process_event_t ev, process_data_t data);
static void process_poll_here(struct process *p);

/* What the other cores sent to this one, delivered here. An event waits in
 * the mailbox while the queue of this core is full. */
static void process_mail_receive(void)
{
  uint8_t to = PROCESS_CORE();

  for (uint8_t from = 0; from < PROCESS_CONF_CORES; from++) {
    if (from == to)
      continue;
    struct mailbox *box = mailbox_for(from, to);
    /* New mail can wait for the next turn. A busy sender must not keep
     * the scheduler in this loop indefinitely. */
    uint8_t head = box->head;
    while (box->tail != head) {
      uint8_t tail = box->tail;
      CC_MEMORY_BARRIER(); /* the index before the entry it shows */
      struct process_mail m = box->slot[tail];
      if (!m.dest || m.dest->state == PROCESS_STATE_EXITING) {
        /* Cancelled or closing. Do not follow a retired pointer. */
      } else if (m.op == PROCESS_MAIL_EVENT) {
        if (!process_post_here(m.dest, m.ev, m.data))
          break;
      } else if (m.op == PROCESS_MAIL_DESTROY) {
        process_destroy(m.dest);
      } else if (m.op == PROCESS_MAIL_PAUSE) {
        process_pause(m.dest);
      } else if (m.op == PROCESS_MAIL_RESUME) {
        process_resume(m.dest);
#if PROCESS_CONF_PIPELINES > 0
      } else if (m.op == PROCESS_MAIL_PIPEIN) {
        /* Publish the wake target only if this request survived teardown. */
        ipc_pipe_t *pipe = (ipc_pipe_t *)m.data;
        pipe->wake_ctx = m.dest;
        pipe->wake_cb = process_ipc_wake;
        m.dest->pipein = pipe;
        m.dest->has_pipein = 1;
      } else if (m.op == PROCESS_MAIL_PIPEOUT) {
        m.dest->pipeout     = (ipc_pipe_t *)m.data;
        m.dest->has_pipeout = 1;
      } else if (m.op == PROCESS_MAIL_UNPIPE) {
        m.dest->has_pipeout = 0;
        m.dest->pipeout     = NULL;
#endif
      } else {
        process_poll_here(m.dest);
      }
      CC_MEMORY_BARRIER(); /* read before the slot is given back */
      box->tail = (uint8_t)((tail + 1u) % PROCESS_CONF_MAILBOX_SIZE);
    }
  }
  if (process_cores[to].overflow_) {
    process_cores[to].overflow_ = 0;
    CC_MEMORY_BARRIER();
    for (struct process *pp = process_list; pp; pp = pp->next) {
      if (pp->remote_destroy) {
        pp->remote_destroy = 0;
        process_destroy(pp);
      }
      if (pp->remote_poll) {
        pp->remote_poll = 0;
        process_poll_here(pp);
      }
    }
  }
}

/* something in a mailbox for this core */
static int process_mail_waiting(void)
{
  uint8_t to = PROCESS_CORE();
  for (uint8_t from = 0; from < PROCESS_CONF_CORES; from++) {
    if (from == to)
      continue;
    struct mailbox *box = mailbox_for(from, to);
    if (box->tail != box->head)
      return 1;
  }
  return process_cores[to].overflow_;
}
#endif /* PROCESS_CONF_CORES > 1 */

/* ================================================================== */
/* §C  Per-process inbox helpers (PROCESS_CONF_EVENT_INBOX)            */
/* ================================================================== */

#if PROCESS_CONF_EVENT_INBOX

/**
 * Push one event into p's private inbox.
 * Returns 1 on success, 0 if full or process is inactive.
 * Caller MUST hold atomic context.
 */
static int process_inbox_push(struct process  *p,
                               process_event_t  ev,
                               process_data_t   data)
{
  if (!p || p->state == PROCESS_STATE_NONE || p->state == PROCESS_STATE_EXITING)
    return 0;

  uint8_t next = (uint8_t)((p->inbox_head + 1u) % PROCESS_CONF_INBOX_SIZE);
  if (next == p->inbox_tail)
    return 0; /* inbox full */

  p->inbox[p->inbox_head].ev   = ev;
  p->inbox[p->inbox_head].data = data;
  p->inbox_head = next;
  return 1;
}

/**
 * Pop one event from p's private inbox into *out.
 * Returns 1 on success, 0 if empty or process is inactive.
 */
static int process_inbox_pop(struct process             *p,
                              struct process_event_entry *out)
{
  if (!p || p->state == PROCESS_STATE_NONE || p->state == PROCESS_STATE_EXITING)
    return 0;
  if (p->state == PROCESS_STATE_INIT || p->inbox_head == p->inbox_tail)
    return 0;

  out->ev   = p->inbox[p->inbox_tail].ev;
  out->data = p->inbox[p->inbox_tail].data;
  out->dest = p;
  p->inbox_tail = (uint8_t)((p->inbox_tail + 1u) % PROCESS_CONF_INBOX_SIZE);
  return 1;
}

#endif /* PROCESS_CONF_EVENT_INBOX */

/* ================================================================== */
/* §D  process_unlink  –  remove a process from the scheduler list     */
/* ================================================================== */

/* The owner schedules cleanup with the existing poll bit. Unlike a post,
 * it cannot fail when the event queue fills. Public polls still ignore
 * exiting processes. */
static void request_poll(struct process *p)
{
  p->needs_poll = 1;
  poll_requested = 1;
  PROCESS_CONF_WAKE();
}

/* A pool slot can be reused as soon as its state becomes NONE. Cancel
 * old directed events before releasing it. Compact towards the head so
 * an ISR can still append at the head while the consumer owns the tail.
 * Private inbox indices are reset by process_start(). */
static void process_unlink(struct process *p)
{
#if IPC_MESSAGES_ENABLED
  ipc_process_exit(p);
#endif
#if PROCESS_CONF_CORES > 1
  if (!retire_mail(p)) {
    p->retiring = 1;
    request_poll(p);
    return;
  }
#endif
  struct process **q = &process_list;
  while (*q && *q != p)
    q = &(*q)->next;
  if (*q)
    *q = p->next;
  p->next = NULL;

  process_num_events_t read = event_head, write = read;
  while (read != event_tail) {
    read = (read ? read : PROCESS_CONF_EVENT_QUEUE_SIZE) - 1;
    if (events[read].dest != p) {
      write = (write ? write : PROCESS_CONF_EVENT_QUEUE_SIZE) - 1;
      if (write != read)
        events[write] = events[read];
    }
  }
  CC_ATOMIC_RESTORE() {
    event_tail = write;
#if PROCESS_CONF_CORES > 1
    CC_MEMORY_BARRIER();
#endif
    p->state = PROCESS_STATE_NONE;
  }
}

static void begin_cleanup(struct process *p)
{
  p->state = PROCESS_STATE_EXITING;
  PT_FINAL(&p->pt);
  request_poll(p);
}

/* ================================================================== */
/* §E  call_process  –  dispatch one event to one process              */
/* ================================================================== */

/* AVR packs state and needs_poll into one byte. An ISR can set that
 * bit between the load and store of either state change around a callback.
 * Protect only the read-modify-write, leaving the callback interruptible.
 * RP2 has an independent byte for needs_poll. */
static CC_ALWAYS_INLINE void dispatch_state(struct process *p, psstate_t state)
{
#if !defined(CC_ARCH_RP2)
  CC_ATOMIC_RESTORE()
#endif
  {
    p->state = state;
  }
}

static void call_process(struct process *p, process_event_t ev, process_data_t data)
{
  uint8_t cleanup = p->state == PROCESS_STATE_EXITING;
  if (cleanup)
    ev = PROCESS_EVENT_EXIT;
  else
    dispatch_state(p, PROCESS_STATE_RUNNING);

  process_current = p;
  ptstate_t ret = p->thread(p, ev, data);
  process_current = NULL;

  if (PT_ISRUNNING(ret)) {
    if (cleanup)
      request_poll(p); /* resume at the yield, never restart PT_FINALLY */
    else if (p->state == PROCESS_STATE_EXITING)
      begin_cleanup(p); /* self-destruction followed by a yield */
    else
      dispatch_state(p, PROCESS_STATE_CALLED);
    return;
  }

  if (PT_ISERROR(ret) && process_error_logger)
    process_error(p, ev, (uint8_t)ret);
  if (ret != PT_FINALIZED && ev == PROCESS_EVENT_MSG && process_error_logger)
    process_warn(p, ev, ERR_CLEAN_LEAKED);

  if (ret == PT_FINALIZED || cleanup) {
    p->state = PROCESS_STATE_EXITING;
    process_unlink(p);
  } else {
    begin_cleanup(p);
  }
}

/* ================================================================== */
/* §F  do_poll / do_event  –  scheduler tick helpers                   */
/* ================================================================== */

/* INIT takes the process's first poll-pass visit. Keep an early poll
 * pending for the next turn. No ring capacity or separate pass is needed.
 * Only the current callback can unlink itself. Keep its successor. */
static void do_poll(void)
{
  if (!poll_requested)
    return;
  poll_requested = 0;
  struct process *next;
  for (struct process *pp = process_list; pp; pp = next) {
    next = pp->next;
    process_event_t ev = PROCESS_EVENT_POLL;
    process_data_t data = NULL;
    if (pp->state == PROCESS_STATE_INIT) {
      ev = PROCESS_EVENT_INIT;
      data = pp->init_args;
      PT_INIT(&pp->pt);
      if (pp->needs_poll)
        poll_requested = 1;
    } else {
      if (!pp->needs_poll || pp->state == PROCESS_STATE_PAUSED)
        continue;
      pp->needs_poll = 0;
#if PROCESS_CONF_CORES > 1
      if (pp->retiring) {
        process_unlink(pp); /* cleanup has already finished */
        continue;
      }
#endif
    }
    call_process(pp, ev, data);
  }
}

/* Only the poll pass advances cleanup, at most once per turn. */
static void deliver(struct process *p, const struct process_event_entry *e)
{
  if (p->state == PROCESS_STATE_CALLED)
    call_process(p, e->ev, e->data);
}

static void do_event(void)
{
  struct process_event_entry e;
#if PROCESS_CONF_EVENT_INBOX
  for (struct process *pp = process_list; pp; pp = pp->next) {
    if (process_inbox_pop(pp, &e)) {
      deliver(pp, &e);
      return;
    }
  }
#endif

  /* Only this core's scheduler consumes entries. A producer can add
   * work after the empty check but cannot take the entry we saw. */
  if (event_head == event_tail)
    return;
  CC_ATOMIC_RESTORE() {
    e = events[event_tail];
    if (e.dest && e.dest->state == PROCESS_STATE_INIT)
      return; /* started inside a poll, outside this turn's sweep */
    event_tail = event_next(event_tail);
  }
  if (e.ev == PROCESS_EVENT_NONE)
    return;
  if (e.dest) {
    deliver(e.dest, &e);
  } else {
    struct process *next;
    for (struct process *pp = process_list; pp; pp = next) {
      next = pp->next;
      deliver(pp, &e);
    }
  }
}

/* ================================================================== */
/* §G  Public API                                                      */
/* ================================================================== */

/* ── process_init ─────────────────────────────────────────────────── */

void process_init(struct process *error_logger)
{
  event_head          = 0;
  event_tail          = 0;
  process_list        = NULL;
  poll_requested      = 0;
  process_error_logger = error_logger;
}

/* ── process_start ────────────────────────────────────────────────── */

static int register_process(struct process *p)
{
  if (!p->thread)
    return 0;
  /* Singleton (device) enforcement: reject if another instance with the
   * same thread pointer is already in the list. */
  if (p->type == PROCESS_TYPE_DEVICE) {
    for (struct process *q = process_list; q != NULL; q = q->next) {
      if (q->thread == p->thread)
        return 0; /* already running */
    }
  }

#if PROCESS_CONF_CORES > 1
  p->core = PROCESS_CORE();
#endif
  /* Insert into the priority-sorted list (stable: equal prio keeps FIFO). */
  struct process **q = &process_list;
  while (*q != NULL && (*q)->prio <= p->prio)
    q = &(*q)->next;
  p->next = *q;
  *q      = p;

#if PROCESS_CONF_CORES > 1
  CC_MEMORY_BARRIER();
#endif
  p->state = PROCESS_STATE_INIT;
  poll_requested = 1;
  PROCESS_CONF_WAKE();
  return 1;
}

int process_start(struct process *p, struct process_args *args)
{
  if (!p || p->state != PROCESS_STATE_NONE)
    return 0;
  p->init_args  = args;
  p->needs_poll = 0;
#if PROCESS_CONF_CORES > 1
  p->remote_poll = p->remote_destroy = p->retiring = 0;
#endif
#if PROCESS_CONF_EVENT_INBOX
  p->inbox_head = 0;
  p->inbox_tail = 0;
#endif
  return register_process(p);
}

/* ── process_new ──────────────────────────────────────────────────── */

static CC_ALWAYS_INLINE struct process *prepare_process(const process_type_t *type, void *storage)
{
  if (!type || !storage)
    return NULL;

  /* Zero the complete instance, including init_args, pending requests,
   * inbox indices, child protothreads and user fields. */
  process_size_t sz = process_instance_size(type);
  memset(storage, 0, sz);

  /* Wire scheduler metadata from the PROGMEM descriptor. */
  struct process *p = (struct process *)storage;

#ifndef PROCESS_CONF_NO_PROCESS_NAMES
  p->name   = (const char *)pgm_read_ptr(&type->name);
#endif
  p->thread = (process_thread_t)pgm_read_ptr(&type->thread);
  p->prio   = pgm_read_byte(&type->prio);
  p->type   = (pstype_t)pgm_read_byte(&type->type);

  return p;
}

struct process *process_new(const process_type_t *type, void *storage)
{
  struct process *p = prepare_process(type, storage);
  return p && register_process(p) ? p : NULL;
}

struct process *process_new_args(const process_type_t *type, void *storage, process_args_t *args)
{
  if (args && args->argc > PROCESS_CONF_MAX_ARGS)
    return NULL;
  struct process *p = prepare_process(type, storage);
  if (!p)
    return NULL;
  p->init_args = args;
  return register_process(p) ? p : NULL;
}

/* ── process_destroy ──────────────────────────────────────────────── */

void process_destroy(struct process *p)
{
  if (!p
      || p->state == PROCESS_STATE_NONE
      || p->state == PROCESS_STATE_EXITING)
    return;

  /* Device instances run until system reset; silently ignore. */
  if (p->type == PROCESS_TYPE_DEVICE)
    return;

#if PROCESS_CONF_CORES > 1
  /* the state of a process is written by its own core */
  if (p->core != PROCESS_CORE()) {
    process_mail_op(p->core, p, PROCESS_MAIL_DESTROY, PROCESS_EVENT_NONE, NULL);
    return;
  }
#endif

  /* A yield in the running thread still writes its continuation. Wait
   * for the return before installing the finalisation continuation. */
  if (p->state == PROCESS_STATE_RUNNING)
    p->state = PROCESS_STATE_EXITING;
  else
    begin_cleanup(p);
}

/* ── process_run ──────────────────────────────────────────────────── */

void process_run(void)
{
#if PROCESS_CONF_CORES > 1
  process_mail_receive();
#endif
  /* A self-polling process or a yielding cleanup cannot block events. */
  do_poll();
  do_event();
}

/* ── process_poll ─────────────────────────────────────────────────── */

#if PROCESS_CONF_CORES > 1
void process_poll(struct process *p)
{
  if (!p
      || p->state == PROCESS_STATE_NONE
      || p->state == PROCESS_STATE_EXITING)
    return;
  /* the needs_poll of a process of another core is its own to write */
  if (p->core != PROCESS_CORE()) {
    process_mail_op(p->core, p, PROCESS_MAIL_POLL, PROCESS_EVENT_NONE, NULL);
    return;
  }
  process_poll_here(p);
}

static void process_poll_here(struct process *p)
#else
void process_poll(struct process *p)
#endif
{
  if (!p
      || p->state == PROCESS_STATE_NONE
      || p->state == PROCESS_STATE_EXITING)
    return;

  request_poll(p);
}

/* ── process_post ─────────────────────────────────────────────────── */

#if PROCESS_CONF_CORES > 1
/* A process of another core gets its event through the mailbox. A
 * broadcast (p NULL) reaches the processes of this core: each core has its
 * own tick. */
int process_post(struct process *p, process_event_t ev, process_data_t data)
{
  if (ev == PROCESS_EVENT_INIT)
    return 0;
  if (p && p->core != PROCESS_CORE())
    return process_mail(p->core, p, ev, data);
  return process_post_here(p, ev, data);
}

static CC_NO_INLINE int process_post_here(struct process *p, process_event_t ev, process_data_t data)
#else
int process_post(struct process *p, process_event_t ev, process_data_t data)
#endif
{
  int ok = 0;
#if PROCESS_CONF_CORES == 1
  if (ev == PROCESS_EVENT_INIT)
    return 0;
#endif

  CC_ATOMIC_RESTORE() {
    if (p && (p->state == PROCESS_STATE_NONE || p->state == PROCESS_STATE_EXITING))
      return 0;
#if PROCESS_CONF_EVENT_INBOX
    if (p != NULL) {
      /* Try the fast per-process inbox first; overflow to global queue. */
      ok = process_inbox_push(p, ev, data);
      if (!ok)
        ok = enqueue_event_nolock(p, ev, data);
    } else {
      ok = enqueue_event_nolock(NULL, ev, data);
    }
#else
    ok = enqueue_event_nolock(p, ev, data);
#endif
  }

  if (ok)
    PROCESS_CONF_WAKE();
  return ok;
}

/* ── process_post_from_isr ────────────────────────────────────────── */

int process_post_from_isr(struct process  *p,
                           process_event_t  ev,
                           process_data_t   data)
{
  /* Identical to process_post; distinct name documents ISR call-site intent. */
  return process_post(p, ev, data);
}

/* ── process_lookup_n ─────────────────────────────────────────────── */

/**
 * Compare a RAM segment [segment, segment+len) against a PROGMEM
 * process name string.  Returns 1 on match.
 */
static int process_match_n(const char *segment, size_t len,
                            const char *progmem_name)
{
  size_t name_len = strlen_P(progmem_name);
  if (len != name_len)
    return 0;
  return strncmp_P(segment, progmem_name, len) == 0;
}

struct process *process_lookup_n(const char *name_segment, size_t len)
{
#if PROCESS_CONF_CORES > 1
  /* the processes of all cores */
  for (struct process *p = process_next(NULL); p != NULL; p = process_next(p)) {
#else
  for (struct process *p = process_list; p != NULL; p = p->next) {
#endif
    const char *pname = PROCESS_NAME_STRING(p);
    if (process_match_n(name_segment, len, pname))
      return p;
  }
  return NULL;
}

/* ================================================================== */
/* §H  Structured logging                                              */
/* ================================================================== */

/**
 * Core log helper.  Allocates a slot from the rotating error pool,
 * fills it, and posts it to the logger process.
 *
 * The rotating pool avoids dynamic allocation.  Oldest entries are
 * silently overwritten when the pool wraps; PROCESS_CONF_ERROR_POOL_SIZE
 * should be tuned to the burst rate expected in the application.
 */
static void process_log(struct process  *src,
                         uint8_t          severity,
                         process_event_t  ev,
                         uint8_t          err)
{
  if (!process_error_logger)
    return;

  uint8_t idx = (uint8_t)(error_pool_idx++ % PROCESS_CONF_ERROR_POOL_SIZE);
  error_pool[idx].source   = src;
  error_pool[idx].severity = severity;
  error_pool[idx].event    = ev;
  error_pool[idx].error    = err;

  /* Post PROCESS_EVENT_ERROR so the logger can filter on event type. */
  process_post(process_error_logger, PROCESS_EVENT_ERROR, &error_pool[idx]);
}

void process_debug  (struct process *src, process_event_t ev, uint8_t code)
{ process_log(src, 1, ev, code); }

void process_flow   (struct process *src, process_event_t ev, uint8_t code)
{ process_log(src, 2, ev, code); }

void process_verbose(struct process *src, process_event_t ev, uint8_t code)
{ process_log(src, 3, ev, code); }

void process_info   (struct process *src, process_event_t ev, uint8_t code)
{ process_log(src, 4, ev, code); }

void process_warn   (struct process *src, process_event_t ev, uint8_t code)
{ process_log(src, 5, ev, code); }

void process_error  (struct process *src, process_event_t ev, uint8_t code)
{ process_log(src, 6, ev, code); }

void process_fatal  (struct process *src, process_event_t ev, uint8_t code)
{ process_log(src, 7, ev, code); }

/* ================================================================== */
/* §I  IPC wake callback                                               */
/* ================================================================== */

#if PROCESS_CONF_PIPELINES > 0
/**
 * process_ipc_wake(ctx)
 *
 * Pass as the wake_cb to ipc_pipe_init() with ctx = &my_proc.base.
 * The pipe will call this from its write path (possibly ISR context)
 * whenever data transitions the pipe from empty to non-empty.
 */
void process_ipc_wake(void *ctx)
{
  struct process *p = (struct process *)ctx;
  if (p)
    process_poll(p);
}
#endif

/* ================================================================== */
/* §J  Introspection and control: what a shell needs                  */
/* ================================================================== */

struct process *process_next(struct process *p)
{
#if PROCESS_CONF_CORES > 1
  /* the processes of all cores, core 0 first */
  uint8_t c = p ? p->core : 0;
  struct process *n = p ? p->next : process_cores[0].process_list_;
  while (!n && ++c < PROCESS_CONF_CORES)
    n = process_cores[c].process_list_;
  return n;
#else
  return p ? p->next : process_list;
#endif
}

int process_pause(struct process *p)
{
  if (!p || p->state != PROCESS_STATE_CALLED)
    return 0;
#if PROCESS_CONF_CORES > 1
  if (p->core != PROCESS_CORE())
    return process_mail_op(p->core, p, PROCESS_MAIL_PAUSE, PROCESS_EVENT_NONE, NULL);
#endif
  p->state = PROCESS_STATE_PAUSED;
  return 1;
}

int process_resume(struct process *p)
{
  if (!p || p->state != PROCESS_STATE_PAUSED)
    return 0;
#if PROCESS_CONF_CORES > 1
  if (p->core != PROCESS_CORE())
    return process_mail_op(p->core, p, PROCESS_MAIL_RESUME, PROCESS_EVENT_NONE, NULL);
#endif
  p->state = PROCESS_STATE_CALLED;
  process_poll(p); /* whatever it missed, it looks again */
  return 1;
}

#if PROCESS_CONF_PIPELINES > 0
int process_connect(struct process *writer, struct process *reader)
{
  ipc_pipe_t *pipe;

  if (!writer || !reader)
    return 0;

  if (writer->type == PROCESS_TYPE_DEVICE) {
    /* what the device receives becomes the input of the reader */
    if (!writer->has_pipein)
      return 0;
    pipe = writer->pipein;
#if PROCESS_CONF_CORES > 1
    if (reader->core != PROCESS_CORE())
      return process_mail_op(reader->core, reader, PROCESS_MAIL_PIPEIN, PROCESS_EVENT_NONE, pipe);
#endif
    pipe->wake_ctx = (void *)reader;
    pipe->wake_cb  = process_ipc_wake;
    reader->pipein     = pipe;
    reader->has_pipein = 1;
    return 1;
  }

  /* a device transmits what is written to its pipeout */
  if (reader->type == PROCESS_TYPE_DEVICE)
    pipe = reader->has_pipeout ? reader->pipeout : NULL;
  else
    pipe = reader->has_pipein ? reader->pipein : NULL;
  if (!pipe)
    return 0;

#if PROCESS_CONF_CORES > 1
  if (writer->core != PROCESS_CORE())
    return process_mail_op(writer->core, writer, PROCESS_MAIL_PIPEOUT, PROCESS_EVENT_NONE, pipe);
#endif
  writer->pipeout     = pipe;
  writer->has_pipeout = 1;
  return 1;
}

void process_disconnect(struct process *writer)
{
  if (!writer || writer->type == PROCESS_TYPE_DEVICE)
    return;
#if PROCESS_CONF_CORES > 1
  if (writer->core != PROCESS_CORE()) {
    process_mail_op(writer->core, writer, PROCESS_MAIL_UNPIPE, PROCESS_EVENT_NONE, NULL);
    return;
  }
#endif
  writer->has_pipeout = 0;
  writer->pipeout     = NULL;
}

struct process *process_reader(const ipc_pipe_t *pipe)
{
#if PROCESS_CONF_CORES > 1
  for (struct process *p = process_next(NULL); p != NULL; p = process_next(p)) {
#else
  for (struct process *p = process_list; p != NULL; p = p->next) {
#endif
    if (p->type == PROCESS_TYPE_DEVICE
          ? (p->has_pipeout && p->pipeout == pipe)
          : (p->has_pipein && p->pipein == pipe))
      return p;
  }
  return NULL;
}
int process_connect_pipe(struct process *writer, ipc_pipe_t *pipe)
{
  if (!writer || !pipe || writer->type == PROCESS_TYPE_DEVICE)
    return 0;
#if PROCESS_CONF_CORES > 1
  if (writer->core != PROCESS_CORE())
    return process_mail_op(writer->core, writer, PROCESS_MAIL_PIPEOUT, PROCESS_EVENT_NONE, pipe);
#endif
  writer->pipeout     = pipe;
  writer->has_pipeout = 1;
  return 1;
}
#endif /* PROCESS_CONF_PIPELINES > 0 */

int process_is_idle(void)
{
#if PROCESS_CONF_EVENT_INBOX
  for (struct process *p = process_list; p; p = p->next)
    if (p->inbox_head != p->inbox_tail)
      return 0;
#endif
#if PROCESS_CONF_CORES > 1
  return !poll_requested && event_head == event_tail && !process_mail_waiting();
#else
  return !poll_requested && event_head == event_tail;
#endif
}

const struct error_info *process_log_entry(uint8_t age)
{
  const struct error_info *e;

  if (age >= PROCESS_CONF_ERROR_POOL_SIZE)
    return NULL;
  e = &error_pool[(uint8_t)(error_pool_idx - 1 - age) % PROCESS_CONF_ERROR_POOL_SIZE];
  return e->severity ? e : NULL;
}
