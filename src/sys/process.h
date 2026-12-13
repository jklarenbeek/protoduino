// file: ./src/sys/process.h
#ifndef __PROCESS_H__
#define __PROCESS_H__

/*
 * process.h  –  protoduino cooperative process scheduler
 * ========================================================
 *
 * QUICK-START (the 80% case)
 * --------------------------
 *
 *   // 1. Declare a process type with any per-instance state you need:
 *   PROCESS_DEFINE(blink, "blink", 2,
 *     uint8_t  led_pin;
 *     uint16_t interval_ms;
 *   );
 *
 *   // 2. Create one static instance:
 *   PROCESS_INSTANCE(blink, blink_proc);
 *
 *   // 3. Write the thread body:
 *   PROCESS_THREAD(blink, ev, data) {
 *     process_blink_t *self = PROCESS_SELF(blink);
 *     PROCESS_BEGIN();
 *     self->led_pin    = 13;
 *     self->interval_ms = 500;
 *     while (1) {
 *       PROCESS_WAIT_EVENT();
 *       // respond to ev / data …
 *     }
 *     PROCESS_END();
 *   }
 *
 *   // 4. Start it:
 *   process_new(&process_type_blink, &blink_proc);
 *
 *   // 5. Drive the scheduler from loop():
 *   void loop() { process_run(); }
 *
 *
 * SCALING DOWN (no user fields, no names, no pipelines)
 * ------------------------------------------------------
 *   Override in protoduino-config.h:
 *     #define PROCESS_CONF_NO_PROCESS_NAMES  1
 *     #define PROCESS_CONF_PIPELINES         0
 *     #define PROCESS_CONF_EVENT_INBOX       0
 *     #define PROCESS_CONF_EVENT_QUEUE_SIZE  4
 *
 *   For zero-overhead processes with no user state:
 *     PROCESS(heartbeat, "hb", 3);
 *     process_new(&process_type_heartbeat, &heartbeat);
 *
 *
 * SCALING UP (pools of processes)
 * --------------------------------
 *   PROCESS_POOL(blink, blink_pool, 4);
 *
 *   process_blink_t *b = blink_pool_alloc();
 *   if (b) process_new(&process_type_blink, b);
 *
 *
 * STRUCT LAYOUT RULES (read once, never forget)
 * ----------------------------------------------
 *   struct pt          is the protothread engine: { lc_t lc; }
 *   struct process     overlays pt and init_args at offset zero.
 *   process_XYZ_t      is the concrete type:      { struct process base; ... }
 *
 *   All three are castable to each other via C99 §6.7.2.1 because the first
 *   member chain is always the same.  The scheduler holds struct process *
 *   exclusively.  Inside a thread body use PROCESS_SELF(name) to get back
 *   to your concrete type.
 *
 *
 * CONFIG KNOBS (override in protoduino-config.h, never here)
 * -----------------------------------------------------------
 *   PROCESS_CONF_EVENT_QUEUE_SIZE   ring slots (1..256, default 4)
 *   PROCESS_CONF_ERROR_POOL_SIZE    rotating error slots  (default 4)
 *   PROCESS_CONF_MAX_ARGS           argv[] size           (default 4)
 *   PROCESS_CONF_EVENT_INBOX        per-process inbox     (default 0)
 *   PROCESS_CONF_INBOX_SIZE         inbox slots (1..256, default 4)
 *   PROCESS_CONF_MAILBOX_SIZE       mailbox slots per direction (1..256, default 16)
 *   PROCESS_CONF_PIPELINES          IPC pipe support      (default 1)
 *   PROCESS_CONF_PIPELINES_MAX_STAGES                     (default 3)
 *   PROCESS_CONF_NO_PROCESS_NAMES   strip name strings    (default undef)
 *
 * See process.conf.h for defaults.
 */

#include <protoduino.h>
#if PROCESS_CONF_PIPELINES > 0
#include "pt/pipe.h"
#endif

/* ------------------------------------------------------------------ */
/* §1  Basic types                                                     */
/* ------------------------------------------------------------------ */

typedef uint8_t  process_event_t;
typedef void    *process_data_t;
typedef uint8_t  process_prio_t;
typedef uint8_t  process_num_events_t;

/** Variable-argument bundle passed via process_data_t when needed. */
typedef struct process_args {
  uint8_t argc;
  void   *argv[PROCESS_CONF_MAX_ARGS];
} process_args_t;

/** Runtime lifecycle state stored in every process struct (3-bit field). */
typedef enum psstate_t {
  PROCESS_STATE_NONE    = 0, /**< slot is free / not registered          */
  PROCESS_STATE_INIT    = 1, /**< started, INIT event not yet processed  */
  PROCESS_STATE_RUNNING = 2, /**< currently executing in call_process()  */
  PROCESS_STATE_CALLED  = 3, /**< suspended, waiting for next event/poll */
  PROCESS_STATE_EXITING = 4, /**< running PT_FINALLY / cleanup blocks    */
  PROCESS_STATE_PAUSED  = 5, /**< paused: no events, no polls, until resumed */
} psstate_t;

/** Process kind: multi-instance process or singleton device/driver. */
typedef enum pstype_t {
  PROCESS_TYPE_PROCESS = 0, /**< multiple instances allowed              */
  PROCESS_TYPE_DEVICE  = 1, /**< singleton: only one instance at a time  */
} pstype_t;

/* ------------------------------------------------------------------ */
/* §2  Standard events                                                 */
/* ------------------------------------------------------------------ */

#define PROCESS_EVENT_NONE  EVENT_NONE      /* 0x00 – no event / idle        */
#define PROCESS_EVENT_INIT  EVENT_INIT      /* 0x01 – sent once on start     */
#define PROCESS_EVENT_POLL  EVENT_POLL      /* 0x02 – poll request           */
#define PROCESS_EVENT_EXIT  EVENT_EXIT      /* 0x03 – process is exiting     */
#define PROCESS_EVENT_ERROR EVENT_ERROR     /* 0xFF – error condition        */
#define PROCESS_EVENT_MSG   EVENT_MSGQ_SEC  /* 0x96 – directed message       */
#define PROCESS_EVENT_PIPE  EVENT_PIPE_READY /* 0x44 – pipe data ready       */

/* ------------------------------------------------------------------ */
/* §3  Error / logging payload                                         */
/* ------------------------------------------------------------------ */

/**
 * Passed as process_data_t to the error-logger process.
 * Layout is stable – logger consumers depend on it.
 */
struct error_info {
  struct process *source;    /**< process that triggered the log entry    */
  uint8_t severity  : 3;    /**< 0=none 1=debug 2=flow 3=verbose
                                  4=info 5=warn 6=error 7=fatal           */
  uint8_t reserved  : 5;
  uint8_t event;             /**< event active when log entry was created */
  uint8_t error;             /**< raw ptstate_t error code                */
};

/* ------------------------------------------------------------------ */
/* §4  Process name helpers (PROGMEM-aware)                            */
/* ------------------------------------------------------------------ */

#ifndef PROCESS_CONF_NO_PROCESS_NAMES
/** Safe PROGMEM name accessor – returns PSTR literal for NULL or unnamed. */
#  define PROCESS_NAME_STRING(p) \
     ((p) == NULL ? PSTR("NULL") : ((p)->name ? (p)->name : PSTR("EMPTY")))
#else
#  define PROCESS_NAME_STRING(p) \
     ((p) == NULL ? PSTR("NULL") : PSTR("EMPTY"))
#endif

/* ------------------------------------------------------------------ */
/* §6  process_thread_t  –  the one true thread signature              */
/* ------------------------------------------------------------------ */

/**
 * Every process thread function has this exact signature.
 *
 * pt_process  –  struct process * for this instance.
 *                Cast to your concrete type via PROCESS_SELF(name).
 *                &pt_process->pt  is the protothread state for PT_BEGIN/END.
 * ev          –  the event that woke this invocation.
 * data        –  optional payload (may be NULL).
 */
typedef ptstate_t (*process_thread_t)(struct process  *pt_process,
                                      process_event_t  ev,
                                      process_data_t   data);

/* ------------------------------------------------------------------ */
/* §5  struct process  –  the scheduler base type                      */
/* ------------------------------------------------------------------ */

/**
 * struct process  –  base scheduler record.
 *
 * The first union stores the argument pointer only until first dispatch.
 * From INIT through cleanup its active member is the protothread. The
 * addresses at offset zero stay the same:
 *
 *   (struct pt *)p       == &p->pt
 *   (struct process *)p  (when p is a concrete process_XYZ_t *)
 *
 * The scheduler only ever holds struct process *.
 * User data lives in the concrete struct produced by PROCESS_DEFINE.
 */
struct process {
  union {
    struct pt pt;                 /* first, from INIT through cleanup */
    struct process_args *init_args; /* before the first dispatch */
  };
  struct process  *next;        /**< intrusive list, sorted by prio       */

#ifndef PROCESS_CONF_NO_PROCESS_NAMES
  const char      *name;        /**< PROGMEM string                       */
#endif

  process_prio_t   prio;        /**< lower numeric = higher priority      */

  psstate_t        state     : 3;
  pstype_t         type      : 2; /**< PROCESS_TYPE_PROCESS / _DEVICE     */
#if defined(CC_ARCH_RP2)
  /* Use the padding before the thread pointer. An IRQ can request a
   * poll with a byte store independent of the scheduler's state. */
  volatile uint8_t needs_poll;
#else
  uint8_t          needs_poll: 1;
#endif
  uint8_t          has_pipein: 1;
  uint8_t          has_pipeout:1;

  process_thread_t thread;      /**< the protothread entry-point          */

#if PROCESS_CONF_CORES > 1
  uint8_t          core;        /**< the core it runs on: the one that started it */
  volatile uint8_t remote_poll;    /**< coalesced when the mailbox is full */
  volatile uint8_t remote_destroy; /**< likewise, teardown wins over a poll */
  uint8_t          retiring;       /**< retry unlink without rerunning cleanup */
#endif

#if PROCESS_CONF_PIPELINES > 0
  ipc_pipe_t *pipein;
  ipc_pipe_t *pipeout;
  size_t      written;          /**< bytes written so far (batch helper)  */
#endif

#if PROCESS_CONF_EVENT_INBOX
  struct {
    process_event_t ev;
    process_data_t  data;
  } inbox[PROCESS_CONF_INBOX_SIZE];
  uint8_t inbox_head;
  uint8_t inbox_tail;
#endif
};

/* ------------------------------------------------------------------ */
/* §7  process_type_t  –  compile-time type descriptor (PROGMEM)       */
/* ------------------------------------------------------------------ */

/* AVR loadable modules use a one-byte size in flash. A wider field
 * occupies existing descriptor padding on RP2 and the host. */
#ifdef CC_ARCH_AVR
typedef uint8_t process_size_t;
#define PROCESS_SIZE_MAX UINT8_MAX
#else
typedef uint16_t process_size_t;
#define PROCESS_SIZE_MAX UINT16_MAX
#endif

#ifdef __cplusplus
#define PROCESS_ASSERT_SIZE(t) static_assert(sizeof(t) <= PROCESS_SIZE_MAX, #t " exceeds process descriptor size")
#else
#define PROCESS_ASSERT_SIZE(t) _Static_assert(sizeof(t) <= PROCESS_SIZE_MAX, #t " exceeds process descriptor size")
#endif

/**
 * One descriptor per named process type, stored in PROGMEM.
 * process_new() reads it to zero-init and wire up a concrete instance.
 * The thread pointer doubles as a type tag for singleton enforcement.
 */
typedef struct {
  const char       *name;   /**< PROGMEM – human-readable type name      */
  process_thread_t  thread; /**< entry point; also used as type identity  */
  process_size_t    size;   /**< sizeof(concrete struct)                  */
  uint8_t           prio;   /**< default scheduling priority              */
  uint8_t           type;   /**< 0 = process, 1 = device (singleton)      */
} process_type_t;

static CC_ALWAYS_INLINE process_size_t process_instance_size(const process_type_t *type)
{
#ifdef CC_ARCH_AVR
  return pgm_read_byte(&type->size);
#else
  return type->size;
#endif
}

/* ------------------------------------------------------------------ */
/* §8  PROCESS_DEFINE / DEVICE_DEFINE                                  */
/* ------------------------------------------------------------------ */

/*
 * PROCESS_DEFINE(name, caption, priority, /* field declarations * /)
 *
 * Emits:
 *   1. PROGMEM name string
 *   2. Forward declaration of the thread function
 *   3. Concrete struct  process_##name##_t  { struct process base; ...fields }
 *   4. PROGMEM type descriptor  process_type_##name
 *
 * __VA_ARGS__ is a verbatim C struct body fragment – one or more field
 * declarations, exactly as they would appear inside struct { ... }.
 *
 * Example:
 *   PROCESS_DEFINE(shell, "shell", 2,
 *     uint8_t input_buf[32];
 *     uint8_t input_idx;
 *     struct pt child_vt;
 *   );
 */
#ifndef PROCESS_CONF_NO_PROCESS_NAMES

#define PROCESS_DEFINE(name, caption, priority, ...)                           \
  static const char process_name_##name[] CC_PROGMEM = caption;               \
  static ptstate_t  process_thread_##name(struct process *pt_process,         \
                                           process_event_t ev,                 \
                                           process_data_t  data);              \
  typedef struct {                                                             \
    struct process base; /* MUST be first – §6.7.2.1 */                       \
    __VA_ARGS__                                                                \
  } process_##name##_t;                                                        \
  PROCESS_ASSERT_SIZE(process_##name##_t);                                     \
  static const process_type_t process_type_##name CC_PROGMEM = {              \
    /*  */ process_name_##name,                                             \
     process_thread_##name,                                           \
     sizeof(process_##name##_t),                                      \
     (priority),                                                      \
     PROCESS_TYPE_PROCESS                                             \
  }

/** Singleton variant – only one instance may run at a time. */
#define DEVICE_DEFINE(name, caption, priority, ...)                            \
  static const char process_name_##name[] CC_PROGMEM = caption;               \
  static ptstate_t  process_thread_##name(struct process *pt_process,         \
                                           process_event_t ev,                 \
                                           process_data_t  data);              \
  typedef struct {                                                             \
    struct process base;                                                       \
    __VA_ARGS__                                                                \
  } process_##name##_t;                                                        \
  PROCESS_ASSERT_SIZE(process_##name##_t);                                     \
  static const process_type_t process_type_##name CC_PROGMEM = {              \
    /*  */ process_name_##name,                                             \
     process_thread_##name,                                           \
     sizeof(process_##name##_t),                                      \
     (priority),                                                      \
     PROCESS_TYPE_DEVICE                                              \
  }

#else /* PROCESS_CONF_NO_PROCESS_NAMES */

#define PROCESS_DEFINE(name, caption, priority, ...)                           \
  static ptstate_t process_thread_##name(struct process *pt_process,          \
                                          process_event_t ev,                  \
                                          process_data_t  data);               \
  typedef struct {                                                             \
    struct process base;                                                       \
    __VA_ARGS__                                                                \
  } process_##name##_t;                                                        \
  PROCESS_ASSERT_SIZE(process_##name##_t);                                     \
  static const process_type_t process_type_##name CC_PROGMEM = {              \
    /*  */ NULL,                                                            \
     process_thread_##name,                                           \
     sizeof(process_##name##_t),                                      \
     (priority),                                                      \
     PROCESS_TYPE_PROCESS                                             \
  }

#define DEVICE_DEFINE(name, caption, priority, ...)                            \
  static ptstate_t process_thread_##name(struct process *pt_process,          \
                                          process_event_t ev,                  \
                                          process_data_t  data);               \
  typedef struct {                                                             \
    struct process base;                                                       \
    __VA_ARGS__                                                                \
  } process_##name##_t;                                                        \
  PROCESS_ASSERT_SIZE(process_##name##_t);                                     \
  static const process_type_t process_type_##name CC_PROGMEM = {              \
    /*  */ NULL,                                                            \
     process_thread_##name,                                           \
     sizeof(process_##name##_t),                                      \
     (priority),                                                      \
     PROCESS_TYPE_DEVICE                                              \
  }

#endif /* PROCESS_CONF_NO_PROCESS_NAMES */

/* ------------------------------------------------------------------ */
/* §9  PROCESS_INSTANCE / PROCESS_POOL                                 */
/* ------------------------------------------------------------------ */

/**
 * PROCESS_INSTANCE(type_name, var_name)
 *
 * Declare zero-initialised storage. Use process_new() to copy the name,
 * thread, priority and kind from the descriptor. Set user fields after
 * process_new() and before the scheduler runs.
 *
 * Example:
 *   PROCESS_INSTANCE(shell, shell_proc);
 *   // later: process_new(&process_type_shell, &shell_proc);
 */
#define PROCESS_INSTANCE(type_name, var_name) \
  static process_##type_name##_t var_name

/**
 * PROCESS_POOL(type_name, pool_name, N)
 *
 * Declares a static array of N instances plus an inline allocator
 * pool_name##_alloc() that returns the first slot in PROCESS_STATE_NONE.
 * Freeing is implicit: when a process exits the scheduler resets its
 * state to PROCESS_STATE_NONE, making the slot available again.
 *
 * Example:
 *   PROCESS_POOL(shell, shell_pool, 4);
 *   process_shell_t *s = shell_pool_alloc();
 *   if (s) process_new(&process_type_shell, s);
 */
#define PROCESS_POOL(type_name, pool_name, N)                                  \
  static process_##type_name##_t pool_name[(N)];                               \
  static process_##type_name##_t *pool_name##_alloc(void) {                    \
    for (uint8_t _i = 0; _i < (N); _i++) {                                    \
      if (pool_name[_i].base.state == PROCESS_STATE_NONE)                      \
        return &pool_name[_i];                                                  \
    }                                                                          \
    return NULL;                                                               \
  }

/* ------------------------------------------------------------------ */
/* §10  PROCESS / DEVICE  –  zero-field compatibility shorthands       */
/* ------------------------------------------------------------------ */

/**
 * PROCESS(name, caption, priority)
 *
 * Define the type and storage together. Start with
 * process_new(&process_type_foo, &foo) for PROCESS(foo, "foo", 2).
 */
#define PROCESS(name, caption, priority)                                       \
  PROCESS_DEFINE(name, caption, priority, /* no user fields */);               \
  PROCESS_INSTANCE(name, name)

/** Singleton zero-field shorthand, analogous to PROCESS. */
#define DEVICE(name, caption, priority)                                        \
  DEVICE_DEFINE(name, caption, priority, /* no user fields */);                \
  PROCESS_INSTANCE(name, name)

/** External reference to a process defined in another translation unit. */
#define PROCESS_EXTERN(name) CC_EXTERN struct process name

/* ------------------------------------------------------------------ */
/* §11  Thread definition macros                                        */
/* ------------------------------------------------------------------ */

/**
 * PROCESS_THREAD(name, ev, data)
 *
 * Opens the thread function body.  pt_process is struct process *;
 * cast it to your concrete type with PROCESS_SELF(name) at the top.
 *
 * Usage:
 *   PROCESS_THREAD(blink, ev, data) {
 *     process_blink_t *self = PROCESS_SELF(blink);
 *     PROCESS_BEGIN();
 *     …
 *     PROCESS_END();
 *   }
 */
#define PROCESS_THREAD(name, ev, data)                                         \
  static ptstate_t process_thread_##name(                                      \
      struct process *pt_process, process_event_t ev, process_data_t data)

/**
 * PROCESS_THREAD_EX(name, pttype, ev, data)
 *
 * Escape hatch: lets you override the first-argument type.  Use only
 * when you have a custom pt-derived struct as the process base.
 */
#define PROCESS_THREAD_EX(name, pttype, ev, data)                              \
  static ptstate_t process_thread_##name(                                      \
      pttype *pt_process, process_event_t ev, process_data_t data)

/**
 * PROCESS_SELF(name)
 *
 * Casts pt_process back to the concrete struct pointer.
 * Safe because base is always the first member (§6.7.2.1).
 *
 *   process_blink_t *self = PROCESS_SELF(blink);
 */
#define PROCESS_SELF(name) ((process_##name##_t *)pt_process)

/* ------------------------------------------------------------------ */
/* §12  Protothread control macros  (reference pt_process->pt)         */
/* ------------------------------------------------------------------ */

/*
 * All macros reference pt_process->pt explicitly.  This makes the
 * expansion correct whether pt_process is struct process * or a
 * concrete process_XYZ_t * (both have the same first-member chain).
 */

#define PROCESS_BEGIN()                  PT_BEGIN(&pt_process->pt)
/* A process without PT_FINALLY has no case for the final continuation. */
#define PROCESS_END()                    PT_END(&pt_process->pt); return PT_FINALIZED
#define PROCESS_EXIT()                   PT_EXIT(&pt_process->pt)
#define PROCESS_WAIT_EVENT()             PT_YIELD(&pt_process->pt)
#define PROCESS_WAIT_EVENT_UNTIL(c)      PT_YIELD_UNTIL(&pt_process->pt, (c))
/* Waits only while c is false. A process that reads its input pipe waits
 * with this: PROCESS_WAIT_EVENT_UNTIL lets go after every byte, and a pipe
 * wakes its reader only when it goes from empty to not empty, so the rest
 * of what arrived at once stayed there until something else happened. */
#define PROCESS_WAIT_UNTIL(c)            PT_WAIT_UNTIL(&pt_process->pt, (c))

/* PT_RAISE saves a handler continuation and returns PT_WAITING. Request
 * the next visit at the raise site so ordinary waits can still sleep. */
#define PROCESS_RAISE(err)                                                   \
  do {                                                                       \
    process_poll(pt_process);                                                \
    PT_RAISE(&pt_process->pt, (err));                                        \
  } while (0)

/* Match PT_CATCH's control flow with a numeric fallback for 16-bit AVR
 * C++. Without a FINALLY case the switch default also receives PT_FINAL. */
#define PROCESS_CATCH_IMPL(handler)                                          \
  do {                                                                       \
    LC_SET(pt_process->pt.lc) return PT_ENDED;                               \
    handler                                                                  \
    PT_ERROR_STATE = (ptstate_t)LC_ERRDEC(pt_process->pt.lc, (lc_t)PT_ERROR); \
    if (PT_ERROR_STATE == PT_FINALIZED) return PT_FINALIZED;                 \
  } while (0);
#define PROCESS_CATCH(err)    PROCESS_CATCH_IMPL(LC_CATCH(pt_process->pt.lc, (err)))
#define PROCESS_CATCHANY()    PROCESS_CATCH_IMPL(LC_CATCHANY(pt_process->pt.lc))
#define PROCESS_RETHROW()                PT_RETHROW(&pt_process->pt)
#define PROCESS_FINALLY()                PT_FINALLY(&pt_process->pt)

#define PROCESS_SPAWN(child, thread)                                         \
  PT_SPAWN(&pt_process->pt, (child),                                         \
           process_child_step(pt_process, &(child)->lc, (thread)))

/* ------------------------------------------------------------------ */
/* §13  process_current  –  scheduler global (read-only in user code)  */
/* ------------------------------------------------------------------ */

/**
 * Set by the scheduler to the process being dispatched.
 * Cleared to NULL after every call_process() returns.
 * Public read is fine; do not write from user code.
 * Use PROCESS_CURRENT() for the safe accessor form.
 */
/* "extern" also in C: without it every C file that includes this header
 * would define the variable again. */
#if PROCESS_CONF_CORES > 1
/* one per core */
#ifdef __cplusplus
extern "C" struct process *process_current_core[PROCESS_CONF_CORES];
#else
extern struct process *process_current_core[PROCESS_CONF_CORES];
#endif
#define process_current (process_current_core[PROCESS_CORE()])
#else
#ifdef __cplusplus
extern "C" struct process *process_current;
#else
extern struct process *process_current;
#endif
#endif
#define PROCESS_CURRENT() (process_current)

/* ------------------------------------------------------------------ */
/* §14  Pipeline macros  (reference pt_process, not process_current)   */
/* ------------------------------------------------------------------ */

#if PROCESS_CONF_PIPELINES > 0
/*
 * These macros reference pt_process directly, eliminating the global
 * dereference that was in the previous version.  They are safe to use
 * at any point inside a PROCESS_THREAD body.
 */

#define PROCESS_SET_PIPEIN(pipe)  \
  (pt_process->pipein = (pipe), pt_process->has_pipein = 1)

#define PROCESS_SET_PIPEOUT(pipe) \
  (pt_process->pipeout = (pipe), pt_process->has_pipeout = 1)

#define PROCESS_PIPEIN()          (pt_process->pipein)
#define PROCESS_PIPEOUT()         (pt_process->pipeout)

#define PROCESS_PIPE_AVAILABLE() \
  ((pt_process->has_pipein)  && (ipc_pipe_available(PROCESS_PIPEIN())  > 0))

#define PROCESS_PIPE_SPACE() \
  ((pt_process->has_pipeout) && (ipc_pipe_space(PROCESS_PIPEOUT()) > 0))

#define PROCESS_PIPE_READ(buf, max_len, read_len_ptr) \
  PT_PIPE_READ_EX(&pt_process->pt, PROCESS_PIPEIN(), \
                  (buf), (max_len), (read_len_ptr))

#define PROCESS_PIPE_WRITE_ATOMIC(buf, len) \
  PT_PIPE_WRITE_ATOMIC_EX(&pt_process->pt, PROCESS_PIPEOUT(), (buf), (len))

#define PROCESS_PIPE_WRITE(buf, len) \
  PT_PIPE_WRITE_EX(&pt_process->pt, PROCESS_PIPEOUT(), \
                   (buf), (len), pt_process->written)

#define PROCESS_PIPE_WRITE_BATCH(buf, len) \
  PT_PIPE_WRITE_BATCH_EX(&pt_process->pt, PROCESS_PIPEOUT(), \
                          (buf), (len), pt_process->written)

/** Wake callback suitable for ipc_pipe_init() – polls the process. */
CC_EXTERN void process_ipc_wake(void *ctx);

#endif /* PROCESS_CONF_PIPELINES > 0 */

/* ------------------------------------------------------------------ */
/* §15  Scheduler public API                                           */
/* ------------------------------------------------------------------ */

/**
 * process_init(error_logger)
 *
 * Must be called once before any other process API.
 * error_logger may be NULL; if set, all process_warn/error/fatal calls
 * post to it via PROCESS_EVENT_ERROR with an error_info * payload.
 */
CC_EXTERN void process_init(struct process *error_logger);

/**
 * process_start(p, args)
 *
 * Register an already configured instance, preserving its user fields.
 * Returns 1 on success, 0 for NULL, a missing thread, an active instance
 * or a duplicate device. The owner delivers INIT on the first poll-pass
 * visit unless destroyed first. Keep args alive until then. No queue or
 * inbox slot is needed. Use process_new() for fresh PROCESS_INSTANCE storage.
 */
CC_EXTERN int process_start(struct process *p, struct process_args *args);

/**
 * process_new(type, storage)
 *
 * Zero-initialise free storage and copy metadata from the descriptor.
 * Returns the registered process or NULL on rejection. INIT receives
 * NULL. Never pass storage that still belongs to a running process.
 *
 * Typical usage with a pool:
 *   process_shell_t *s = shell_pool_alloc();
 *   if (s) process_new(&process_type_shell, s);
 */
CC_EXTERN struct process *process_new(const process_type_t *type, void *storage);

/* Like process_new, with caller-owned data for the first INIT event.
 * Keep args and the referenced values outside storage and alive through INIT. */
CC_EXTERN struct process *process_new_args(const process_type_t *type, void *storage,
                                           process_args_t *args);

/**
 * process_destroy(p)
 *
 * The owner schedules PT_FINALLY even for a paused process or full local
 * queue. Each cleanup step receives PROCESS_EVENT_EXIT and NULL. A yield
 * requests another turn. Storage may be reused only after state is NONE.
 * A full mailbox coalesces remote destroy requests per destination.
 * Stop external senders before releasing an address. Queued work for a
 * retiring process is cancelled before the slot becomes free.
 *
 * PROCESS_TYPE_DEVICE instances cannot be stopped at runtime; the call
 * is silently ignored for them (devices run until system reset).
 *
 * Replaces the old process_exit().
 */
CC_EXTERN void process_destroy(struct process *p);

/**
 * process_run()
 *
 * One iteration of the cooperative scheduler.  Call from loop().
 *
 *   1. Receive pending mail up to each sender's current head (multicore).
 *   2. Make one priority-ordered pass over INIT, polls and cleanup.
 *   3. Dispatch at most one queued event, checking private inboxes first.
 * A process can receive both a poll and an event. Keep each step short.
 */
CC_EXTERN void process_run(void);

/**
 * process_poll(p)
 *
 * Request a poll on the next eligible pass. A poll received before INIT
 * stays pending for the following pass. Safe to call from an ISR.
 */
CC_EXTERN void process_poll(struct process *p);

/* A child raising locally needs another call. A returned error makes
 * PT_SPAWN raise in the parent, which also needs another call. Keep
 * both checks local to PROCESS_SPAWN and leave ordinary waits asleep. */
static CC_ALWAYS_INLINE ptstate_t process_child_step(struct process *p,
                                                    const lc_t *resume,
                                                    ptstate_t state)
{
  if (PT_ISERROR(state) ||
      (state == PT_WAITING && *resume >= LC_ERRENC(PT_ERROR) &&
       *resume < LC_ERRENC(PT_FINALIZED)))
    process_poll(p);
  return state;
}

/**
 * process_post(p, ev, data)
 *
 * Enqueue atomically. NULL broadcasts on this core. Returns 1 if queued,
 * 0 on overflow, a closed target or the scheduler-reserved INIT event.
 * Remote success means the message entered the mailbox.
 * Safe to call from ISR (uses CC_ATOMIC_RESTORE).
 *
 * If PROCESS_CONF_EVENT_INBOX is enabled and p != NULL, the event is
 * placed in p's private inbox first; if that is full it falls through
 * to the shared global queue.
 */
CC_EXTERN int process_post(struct process *p, process_event_t ev,
                            process_data_t data);

/**
 * process_post_from_isr(p, ev, data)
 *
 * Explicit ISR alias for process_post.  Same behaviour; the distinct
 * name makes call-sites self-documenting.
 */
CC_EXTERN int process_post_from_isr(struct process *p, process_event_t ev,
                                     process_data_t data);

/**
 * process_lookup_n(name_segment, len)
 *
 * Find the first running process whose PROGMEM name matches the
 * RAM string [name_segment, name_segment+len).  Returns NULL if not found.
 */
CC_EXTERN struct process *process_lookup_n(const char *name_segment, size_t len);

/**
 * process_next(p)
 *
 * Walk the processes the scheduler knows, in priority order.
 * process_next(NULL) is the first one; NULL ends the walk.
 */
CC_EXTERN struct process *process_next(struct process *p);

/**
 * process_pause(p) / process_resume(p)
 *
 * A paused process gets no events and no polls. Events addressed to it are
 * dropped; a poll stays pending and is delivered when it is resumed.
 * Only a process that is waiting (PROCESS_STATE_CALLED) can be paused, so a
 * process cannot pause itself. Both return 1 on success, 0 otherwise.
 */
CC_EXTERN int process_pause(struct process *p);
CC_EXTERN int process_resume(struct process *p);

#if PROCESS_CONF_PIPELINES > 0
/**
 * process_connect(writer, reader)
 *
 * Make the output of writer the input of reader, as a shell pipe does.
 * The pipe is owned by whoever published it:
 *   - a process that can be written to has set its pipein
 *     (PROCESS_SET_PIPEIN), and the writer's pipeout becomes that pipe;
 *   - a device publishes what it receives as pipein and what it transmits
 *     as pipeout, so writing to a device means writing to its pipeout, and
 *     reading from a device means taking its pipein as one's own.
 * Returns 1 on success, 0 when there is no such pipe.
 *
 * process_disconnect(writer) takes the output of writer away again.
 * process_reader(pipe) is the process that consumes a pipe, or NULL.
 */
CC_EXTERN int process_connect(struct process *writer, struct process *reader);
CC_EXTERN void process_disconnect(struct process *writer);
CC_EXTERN struct process *process_reader(const ipc_pipe_t *pipe);

/**
 * process_connect_pipe(writer, pipe)
 *
 * Make the output of writer go into one particular pipe. For a reader that
 * owns more than one input, such as a process that watches two signals:
 * process_connect() only knows the one a process has published.
 * Returns 1 on success, 0 when either is missing.
 */
CC_EXTERN int process_connect_pipe(struct process *writer, ipc_pipe_t *pipe);
#endif

/**
 * process_is_idle()
 *
 * True when this core has no poll or cleanup to run, no queued events
 * (including private inboxes) and no waiting mail. See sys/idle.h for
 * the platform's check and sleep sequence.
 */
CC_EXTERN int process_is_idle(void);

/**
 * process_log_entry(age)
 *
 * The log entries the kernel still holds, newest first: age 0 is the last
 * one written. NULL when there is none that old. The pool only fills when
 * process_init() was given a logger.
 */
CC_EXTERN const struct error_info *process_log_entry(uint8_t age);

/* ------------------------------------------------------------------ */
/* §16  Structured logging API                                         */
/* ------------------------------------------------------------------ */
/*
 * Each function posts an error_info record to the registered logger.
 * If no logger was set in process_init(), all calls are no-ops.
 *
 * severity mapping:
 *   debug=1  flow=2  verbose=3  info=4  warn=5  error=6  fatal=7
 */
CC_EXTERN void process_debug  (struct process *src, process_event_t ev, uint8_t code);
CC_EXTERN void process_flow   (struct process *src, process_event_t ev, uint8_t code);
CC_EXTERN void process_verbose(struct process *src, process_event_t ev, uint8_t code);
CC_EXTERN void process_info   (struct process *src, process_event_t ev, uint8_t code);
CC_EXTERN void process_warn   (struct process *src, process_event_t ev, uint8_t code);
CC_EXTERN void process_error  (struct process *src, process_event_t ev, uint8_t code);
CC_EXTERN void process_fatal  (struct process *src, process_event_t ev, uint8_t code);

/* ------------------------------------------------------------------ */
/* §17  Compatibility aliases  (do not use in new code)                */
/* ------------------------------------------------------------------ */

/**
 * process_exit() is DEPRECATED.  Use process_destroy() in all new code.
 * Kept only so existing sketches compile without changes.
 */
#define process_exit(p) process_destroy(p)

/* ------------------------------------------------------------------ */
/* End of process.h                                                    */
/* ------------------------------------------------------------------ */
#endif /* __PROCESS_H__ */