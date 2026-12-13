# Protoduino Process Scheduler
### Developer & Maintainer Reference — v2.0
> Cooperative multitasking on 2 KB of SRAM

---

## Table of Contents

1. [Introduction](#1-introduction)
2. [Core Concepts](#2-core-concepts)
3. [Struct Layout & Cast Safety](#3-struct-layout--cast-safety)
4. [Defining Process Types](#4-defining-process-types)
5. [Writing Thread Bodies](#5-writing-thread-bodies)
6. [The Scheduler Loop](#6-the-scheduler-loop)
7. [Events & Polling](#7-events--polling)
   - [Message subscriptions](#77-message-subscriptions)
8. [IPC Pipes](#8-ipc-pipes)
9. [Structured Logging](#9-structured-logging)
10. [Pools & Multiple Instances](#10-pools--multiple-instances)
11. [Configuration Reference](#11-configuration-reference)
12. [Migration Guide (v1 → v2)](#12-migration-guide-v1--v2)
13. [Internals for Maintainers](#13-internals-for-maintainers)
- [Appendix A — Complete API Quick-Reference](#appendix-a--complete-api-quick-reference)

---

## 1. Introduction

Protoduino is a cooperative process scheduler for resource-constrained AVR microcontrollers — think Arduino Uno or Mega: 2 KB of SRAM, no heap, no `malloc`. It lets you write multiple concurrent tasks (processes) using a clean, readable macro API while the entire runtime fits in a few hundred bytes of flash.

This document is the single authoritative reference for anyone writing code that uses the scheduler (**developers**) or maintaining the scheduler itself (**maintainers**). It covers every public API, explains the design decisions behind them, and gives concrete, copy-pasteable examples for every feature.

### What makes this scheduler different

| Property | Detail |
|---|---|
| **Zero dynamic allocation** | Every byte of SRAM is accounted for at link time. Processes, pipes, and event queues are all static arrays. |
| **Predictable latency** | Each `process_run()` makes at most one poll pass and handles up to one queued event. A broadcast can invoke every active process on the local core. |
| **Ergonomic API** | The Clay-inspired macro system lets you describe a process as a type with named fields, not as a struct full of `static` locals. |
| **Fully scalable** | Strip everything you don't need via config knobs: names, inboxes, pipelines. The minimal build is as small as Contiki's original protothread core. |

> **TARGET HARDWARE** — All examples assume an AVR ATmega328P (Arduino Uno) unless stated otherwise. The scheduler compiles clean on any C99 toolchain including ARM Cortex-M and host GCC for unit testing.

---

## 2. Core Concepts

### 2.1 Cooperative multitasking

The scheduler is **cooperative**, not preemptive. A process runs until it explicitly yields control by calling one of the `PROCESS_WAIT_*` macros. No task can be interrupted mid-execution by another task (only by hardware ISRs). This means no mutexes are needed between processes — just careful use of yield points.

The trade-off: a process that never yields will starve everything else. Design every process to yield frequently, especially in loops that poll hardware.

```mermaid
sequenceDiagram
    participant mainloop as loop()
    participant sched as process_run()
    participant A as Process A
    participant B as Process B

    mainloop->>sched: call
    sched->>A: dispatch event
    A->>A: execute until PROCESS_WAIT_*
    A-->>sched: yield (PT_YIELDED)
    sched-->>mainloop: return

    mainloop->>sched: call
    sched->>B: dispatch event
    B->>B: execute until PROCESS_WAIT_*
    B-->>sched: yield (PT_YIELDED)
    sched-->>mainloop: return
```

### 2.2 Protothreads

A protothread is a **stackless coroutine** that resumes from the same point it last yielded. The underlying mechanism is a Duff's Device `switch` statement stored in a single `lc_t` (line counter) field inside `struct pt`. The scheduler carries one `struct pt` per process inside `struct process`.

Because protothreads are stackless, **local variables inside a thread body do not survive a yield**. Use per-process struct fields (declared in `PROCESS_DEFINE`) for any state that must persist across yields.

> ⚠️ **IMPORTANT** — Never use plain `static` local variables for state that must survive a `PROCESS_WAIT_*` call. Static locals are shared across all re-entries and all instances of the same process type. Store persistent state in the concrete process struct accessed via `PROCESS_SELF`.

### 2.3 Events

Processes communicate via **events**. An event is a small record `(dest, ev, data)`. A post enters a fixed-size ring atomically. Each `process_run()` checks for one queued event after servicing polls, even if a process polls itself again.

If `dest == NULL`, the event is **broadcast** to active processes on the posting core.

### 2.4 Polls

A poll is a **lightweight notification** without ring-buffer overhead. Calling `process_poll(p)` sets a flag on `p` and raises `poll_requested`. The next poll pass calls flagged, runnable processes with `PROCESS_EVENT_POLL` before handling a queued event. Polls are the right tool for ISR-to-process wakeup.

```mermaid
flowchart TD
    ISR["Hardware ISR\n(e.g. UART RX byte)"]
    ipc["ipc_pipe_write()"]
    wake["process_ipc_wake()\n→ process_poll(p)"]
    flag["p->needs_poll = 1\npoll_requested = 1"]
    run["process_run()"]
    poll["do_poll() sweeps list\ndispatches PROCESS_EVENT_POLL"]
    thread["Process thread\ndrains pipe"]

    ISR --> ipc --> wake --> flag
    run --> poll --> thread
```

---

## 3. Struct Layout & Cast Safety

Understanding the three-level struct hierarchy is essential. Get it wrong and you will corrupt the protothread `lc` or overwrite scheduler metadata.

### 3.1 The three levels

| Level | Type | Role |
|---|---|---|
| 1 — protothread engine | `struct pt` | Contains only `lc_t lc`. The Duff's Device resume point. |
| 2 — scheduler base | `struct process` | An anonymous union holds the start arguments and later `struct pt pt` at offset zero. Scheduler metadata includes `next`, `name`, `prio`, `state`, thread pointer, optional pipe/inbox fields. |
| 3 — concrete process | `process_XYZ_t` | First member is `struct process base`. User fields follow. Produced by `PROCESS_DEFINE`. |

```mermaid
block-beta
  columns 1
  block:concrete["process_shell_t (concrete)"]
    block:base["struct process base  ← offset 0"]
      block:pt["init_args then struct pt pt  ← offset 0"]
        lc["lc_t lc  ← offset 0  (resume point)"]
      end
      meta["next · name · prio · state · type\nneeds_poll · thread · pipein · pipeout"]
    end
    user["uint8_t input_buf[32]\nuint8_t input_idx\n...user fields..."]
  end
```

### 3.2 Base addresses and startup storage

The base, the union at offset zero and its active member share the **same address**. The scheduler reads the argument pointer before initializing the continuation. Use the protothread member only from the first dispatch onwards.

```c
// All three point to the same address:
process_shell_t  *concrete  = &shell_proc;
struct process   *base      = &shell_proc.base;    // explicit field
struct pt        *pt_engine = &shell_proc.base.pt; // explicit field

// Also valid via §6.7.2.1:
(struct process *) concrete  == base       // true
(struct pt *)      base      == pt_engine  // true
```

The scheduler always stores and accepts `struct process *`. Inside a thread body, cast back to the concrete type with `PROCESS_SELF(name)`.

---

## 4. Defining Process Types

### 4.1 `PROCESS_DEFINE` — the primary macro

Use `PROCESS_DEFINE` to declare a named process type with per-instance state. The `...` argument is a verbatim C struct body — field declarations exactly as they would appear inside `struct { }`. No special syntax.

```c
PROCESS_DEFINE(blink, "blink", 2,
  uint8_t  led_pin;
  uint16_t interval_ms;
  uint8_t  state;
);
```

This single macro emits four things:

```mermaid
flowchart LR
    macro["PROCESS_DEFINE(blink, ...)"]
    n["① PROGMEM name string\nprocess_name_blink[]"]
    f["② Thread forward-decl\nprocess_thread_blink(...)"]
    t["③ Concrete struct type\nprocess_blink_t"]
    d["④ PROGMEM type descriptor\nprocess_type_blink"]

    macro --> n
    macro --> f
    macro --> t
    macro --> d
```

### 4.2 `DEVICE_DEFINE` — singleton variant

Identical to `PROCESS_DEFINE` but sets `.type = PROCESS_TYPE_DEVICE` in the descriptor. A second registration with the same device thread on this core fails. `process_start()` returns zero and `process_new()` returns `NULL`.

```c
DEVICE_DEFINE(uart_driver, "uart0", 0,
  ipc_pipe_t *rx;
  ipc_pipe_t *tx;
);
```

### 4.3 `PROCESS` — zero-field shorthand

For processes that carry no user state, `PROCESS(name, caption, prio)` is a one-liner that expands to `PROCESS_DEFINE` + `PROCESS_INSTANCE`. Fully compatible with existing protoduino sketches.

```c
// Simplest possible process:
PROCESS(heartbeat, "heartbeat", 5);

// Start it:
process_new(&process_type_heartbeat, &heartbeat);
```

Use the descriptor with `process_new()` for fresh storage. The shorthand
provides both the descriptor and the instance.

Each descriptor stores the size of the whole instance, including its
`struct process` base. AVR keeps the one-byte field used by loadable
modules and accepts up to 255 bytes. RP2 and host builds use a two-byte
field in existing padding, allowing up to 65,535 bytes. The field offsets
on these platforms have changed. Rebuild all translation units together.

`PROCESS_DEFINE` and `DEVICE_DEFINE` reject larger instances at compile
time. For a manually initialized descriptor, apply
`PROCESS_ASSERT_SIZE(my_process_t);` to the complete type. Read the size
with `process_instance_size(&process_type_name)`. Put large buffers in
caller-owned storage when a process only needs a pointer to them.

### 4.4 `PROCESS_INSTANCE` — static single instance

Declares zero-initialised storage. Call `process_new()` to install the
thread, name, priority and kind from its descriptor. Set user fields
after that call and before the scheduler runs.

```c
PROCESS_DEFINE(shell, "shell", 2,
  uint8_t input_buf[32];
  uint8_t input_idx;
);

PROCESS_INSTANCE(shell, shell_proc);

if (process_new(&process_type_shell, &shell_proc))
  shell_proc.input_idx = 0;
```

### 4.5 Macro expansion summary

```mermaid
flowchart TD
    pd["PROCESS_DEFINE(shell, 'shell', 2,\n  uint8_t input_buf[32];\n  uint8_t input_idx;\n)"]
    pi["PROCESS_INSTANCE(shell, shell_proc)"]

    pd -->|"emits"| type["process_shell_t {\n  struct process base;\n  uint8_t input_buf[32];\n  uint8_t input_idx;\n}"]
    pd -->|"emits"| desc["process_type_shell (PROGMEM) {\n  .name   = process_name_shell\n  .thread = process_thread_shell\n  .size   = sizeof(process_shell_t)\n  .prio   = 2\n  .type   = PROCESS_TYPE_PROCESS\n}"]
    pi -->|"declares"| inst["static process_shell_t shell_proc\n(zero-initialised)"]
```

---

## 5. Writing Thread Bodies

### 5.1 `PROCESS_THREAD`

The thread function is opened with `PROCESS_THREAD(name, ev, data)`. The implicit first parameter `pt_process` is `struct process *` — all `PROCESS_*` macros inside the body use it directly.

```c
PROCESS_THREAD(blink, ev, data)
{
  blink_t *self = PROCESS_SELF(blink);  // cast once at the top

  PROCESS_BEGIN();

  self->led_pin     = 13;
  self->interval_ms = 500;

  while (1) {
    PROCESS_WAIT_EVENT_UNTIL(ev == PROCESS_EVENT_POLL);
    digitalWrite(self->led_pin, !digitalRead(self->led_pin));
  }

  PROCESS_END();
}
```

### 5.2 `PROCESS_SELF` — accessing user fields

`PROCESS_SELF(name)` casts `pt_process` (`struct process *`) back to `process_name_t *`. Always safe because `struct process base` is the first member of the concrete struct.

```c
// At the top of every thread body that has user fields:
blink_t *self = PROCESS_SELF(blink);

// Then use self-> for all persistent state:
self->led_pin     = 13;
self->interval_ms = 500;
```

### 5.3 Control flow macros

| Macro | Underlying operation | Behaviour |
|---|---|---|
| `PROCESS_BEGIN()` | `PT_BEGIN(&pt_process->pt)` | Opens the protothread. Must be the first statement. |
| `PROCESS_END()` | `PT_END(&pt_process->pt)` | Closes the protothread. Process finalises when reached. |
| `PROCESS_EXIT()` | `PT_EXIT(&pt_process->pt)` | Early exit — triggers PT_FINALLY cleanup blocks. |
| `PROCESS_WAIT_EVENT()` | `PT_YIELD(...)` | Yield unconditionally. Resumes on next event. |
| `PROCESS_WAIT_EVENT_UNTIL(c)` | `PT_YIELD_UNTIL(..., c)` | Yield and retry until condition `c` is true. |
| `PROCESS_SPAWN(child, thread)` | `PT_SPAWN(...)` | Wait for a child and schedule deferred errors. |
| `PROCESS_RAISE(err)` | `process_poll` + `PT_RAISE` | Save an error code from 4 to 254 and yield to the scheduler. |
| `PROCESS_CATCH(err)` | `LC_CATCH` | Handle one code. |
| `PROCESS_CATCHANY()` | `LC_CATCHANY` | Handle remaining errors. Cleanup never counts as an error. |
| `PROCESS_RETHROW()` | `PT_RETHROW` | Return the caught error to the scheduler. |
| `PROCESS_FINALLY()` | `PT_FINALLY` | Enter cleanup, including on cancellation. |

### 5.4 Child protothreads

Give the child persistent storage inside `PROCESS_DEFINE`. Pass a stable
pointer to the same child on every visit. An ordinary child wait lets
the scheduler sleep. If the direct child calls `PT_RAISE`, the parent
requests a poll to resume the child. If the child returns an error,
`PROCESS_SPAWN` raises it in the parent and requests the parent's next
visit. A standalone protothread still relies on its caller for scheduling.

```c
PROCESS_DEFINE(parser, "parser", 3,
  struct pt child_vt;   // child protothread state
  uint8_t   esc_buf[8];
  uint8_t   esc_idx;
);

PROCESS_THREAD(parser, ev, data) {
  process_parser_t *self = PROCESS_SELF(parser);
  PROCESS_BEGIN();

  // Spawn child — suspends this process until child returns
  PROCESS_SPAWN(&self->child_vt,
           vt_parse_thread(&self->child_vt,
                           self->esc_buf, &self->esc_idx));

  PROCESS_CATCHANY() {
    PROCESS_RETHROW();
  }
  PROCESS_END();
}
```

### 5.5 Handling events

```c
PROCESS_THREAD(sensor, ev, data) {
  PROCESS_BEGIN();

  // Set up the hardware on entry, before the first wait.
  while (1) {
    PROCESS_WAIT_EVENT();

    if (ev == PROCESS_EVENT_POLL) {
      // ISR woke us to read the sensor

    } else if (ev == PROCESS_EVENT_MSG) {
      // Directed message with payload
      struct my_msg *m = (struct my_msg *)data;
      handle_message(m);

    } else if (ev == PROCESS_EVENT_EXIT) {
      // A caller posted an explicit shutdown request.
      PROCESS_EXIT();
    }
  }

  PT_FINALLY(&pt_process->pt)
  // Release resources here, including on process_destroy().
  PROCESS_END();
}
```

### 5.6 Deferred errors

Use `PROCESS_RAISE` inside a process when a handler should run on the next
visit. Supply a matching `PROCESS_CATCH` or a `PROCESS_CATCHANY` block.
With no other traffic the handler runs on the next `process_run()`.
An event already queued for the process can reach the handler sooner,
in the event phase of the same turn. Read the code from `PT_ERROR_STATE`.
Use it before yielding again.

```c
PROCESS_DEFINE(consumer, "consumer", 2, uint8_t last_error;);

PROCESS_THREAD(consumer, ev, data) {
  process_consumer_t *self = PROCESS_SELF(consumer);
  PROCESS_BEGIN();
  for (;;) {
    PROCESS_WAIT_EVENT();
    if (ev == PROCESS_EVENT_MSG && !data)
      PROCESS_RAISE(ERR_ARG_INVALID);
    // Handle the message here.
  }
  PROCESS_CATCHANY() {
    self->last_error = (uint8_t)PT_ERROR_STATE;
    PROCESS_RETHROW();
  }
  PROCESS_END();
}
```

The poll needs no event slot. Rethrowing offers the error to the
configured logger through an ordinary queued event, which can fail
when the queue is full. Cancellation before the handler runs takes
precedence and enters cleanup. The process catch-all skips the reserved
finalization code 255 even when there is no `PROCESS_FINALLY()` block.

---

## 6. The Scheduler Loop

### 6.1 `process_init`

Call once at startup before any other scheduler function. Pass an optional error-logger process (or `NULL`).

```c
void setup() {
  process_init(NULL);                   // no logger
  // — or —
  process_init(&logger_proc.base);      // structured logging

  process_new(&process_type_shell, &shell_proc);
}
```

But you could also use autostart to do most of the initialization, including IPC, automatically.

```c
void setup() {
  protoduino_start();
}
```

### 6.2 `process_run`

Call from Arduino's `loop()`. One priority pass can start several
processes. Each process it visits can handle one INIT, poll or cleanup
step. A queued event can follow in the same turn. Keep handlers short,
especially when registering several processes together.

```mermaid
flowchart TD
    run["process_run()"] --> mail["Receive pending mail on multicore builds"]
    mail --> poll{"Startup, poll or cleanup pending?"}
    poll -- yes --> sweep["One pass in priority order"]
    sweep --> inbox
    poll -- no --> inbox{"Private inbox ready?"}
    inbox -- yes --> dispatch["Pop one entry and check its recipient"]
    inbox -- no --> queue{"Shared ring ready?"}
    queue -- no --> done["Return"]
    queue -- yes --> entry["Pop one directed event or broadcast"]
    entry --> deliver["Visit eligible recipients"] --> done
    dispatch --> done
```

`process_is_idle()` checks for starts, polls, scheduled cleanup, queued
events, enabled inboxes and incoming mail. Use the platform's
[idle routine](power.md) to avoid a race between checking and sleeping.

```c
void loop() {
  process_run();   // one tick — call repeatedly
}
```

### 6.3 `process_start`

Use this lower-level call on the owning core when the instance already
has a thread and its other metadata. It preserves user fields and returns
`1` on registration. A null pointer, missing thread, active instance or
duplicate device returns `0`. Code storing a pointer to this function
must use the new `int` return type. Calls that ignore the result still
compile.

```c
// Restart a configured instance after cleanup. Keep args alive through INIT.
static struct process_args args;
if (shell_proc.base.state == PROCESS_STATE_NONE) {
  shell_proc.input_idx = 0;
  if (!process_start(&shell_proc.base, &args)) return;
}
```

### 6.4 `process_new`

Use this call for fresh storage from `PROCESS_INSTANCE` or a pool.
It clears the whole instance, copies the metadata from the PROGMEM
descriptor and registers it with null arguments. Pass only free storage.
It returns the process pointer on success and `NULL` on rejection.

```c
process_shell_t *s = shell_pool_alloc();
if (s) {
  // process_new zero-inits s entirely — user fields start at 0.
  struct process *p = process_new(&process_type_shell, s);
  if (!p) { /* singleton conflict or invalid argument */ }
}
```

Use `process_new_args(type, storage, args)` with fresh storage and a
caller-owned `process_args_t` to deliver the argument vector as INIT data.
It checks the count and stores the pointer before registration. A null
pointer has the same effect as `process_new(type, storage)`.

These calls return before the thread runs. Even a full queue leaves room
for startup. The first scheduler visit delivers exactly one
`PROCESS_EVENT_INIT` unless destruction has already requested cleanup.
An early poll stays pending for the next pass. A broadcast reaches
processes that have finished INIT by dispatch time. If a callback starts
a child after its place in the pass, a directed event for the child
waits until its first visit. A broadcast skips that child.

The scheduler reuses the continuation's storage for the argument pointer
until dispatch. Keep the arguments valid until the process consumes them.
Order [12](optimization-campaign.md#12-process-startup-and-mailbox-reuse)
measures the cost of starting a group in one turn.

### 6.5 `process_destroy`

The owning scheduler marks the process `EXITING`, even when paused, and
schedules `PT_FINALLY` through the poll flag. Cleanup needs no free queue
slot, tick, explicit post or extra poll. A running process can request its
own destruction. It must still return control to the scheduler.

A cleanup step receives `PROCESS_EVENT_EXIT` with `NULL` data. If it yields,
the scheduler resumes it once on the next turn. Ordinary events no longer
reach it. Finish in a bounded number of steps. A wait for an ordinary
message here could keep the processor awake indefinitely.

After cleanup the scheduler removes the process and discards directed
events for it in the local ring before setting its state to
`PROCESS_STATE_NONE`. Private inboxes are reset on start. Keep the
storage alive throughout cleanup. For a remote request, also follow the
[mailbox lifetime rules](rp2.md#both-cores).

```c
process_destroy(&shell_proc.base);
// shell_proc.base.state == PROCESS_STATE_NONE after cleanup completes
```

> **DEVICES** — `process_destroy()` is silently ignored for `PROCESS_TYPE_DEVICE` instances. Devices run until system reset by design.

---

## 7. Events & Polling

### 7.1 `process_post` — enqueue an event

Returns `1` when queued. Overflow, a closed target or a caller-supplied
`PROCESS_EVENT_INIT` returns `0`. A remote success means the message
entered the mailbox. Safe to call from an ISR. `p == NULL` broadcasts on this core.

```c
// Directed event with payload:
process_post(&logger_proc.base, PROCESS_EVENT_MSG, &my_payload);

// Broadcast to runnable processes on this core at dispatch time
process_post(NULL, MY_CUSTOM_EVENT, NULL);

// From an ISR (identical behaviour, self-documenting name):
process_post_from_isr(&sensor_proc.base, PROCESS_EVENT_POLL, NULL);
```

### 7.2 Event flow: directed vs broadcast

```mermaid
sequenceDiagram
    participant Sender
    participant Queue as Ring Buffer
    participant Sched as process_run()
    participant A as Process A
    participant B as Process B
    participant C as Process C

    Note over Sender,Queue: Directed post  (dest = Process B)
    Sender->>Queue: process_post(&B, ev, data)
    Queue-->>Sender: ok=1
    Sched->>Queue: dequeue
    Sched->>B: call_process(ev, data)
    B-->>Sched: PT_YIELDED

    Note over Sender,Queue: Broadcast post  (dest = NULL)
    Sender->>Queue: process_post(NULL, ev, data)
    Sched->>Queue: dequeue
    Sched->>A: call_process(ev, data)
    Sched->>B: call_process(ev, data)
    Sched->>C: call_process(ev, data)
```

### 7.3 `process_poll` — lightweight ISR wakeup

Use `process_poll(p)` to wake a local pipe reader from an ISR. It sets
a flag without consuming a queue slot. Repeated polls coalesce, so the
reader should check its pipe again before waiting. A runnable process
receives `PROCESS_EVENT_POLL` on the next poll pass that sees its flag,
before the scheduler takes a queued event.

A poll requested during a callback survives the return to the scheduler.
AVR protects the packed state changes on entry and return while leaving
the callback interruptible. RP2 gives the poll flag a separate byte in
the existing padding. Rebuild RP2 sketches and libraries together after
[optimization order 08](optimization-campaign.md#generated-dfa-and-interrupt-polls)
because the flag layout changed.

```c
// Inside an ISR — ipc_pipe_write() calls the wake_cb automatically:
static void on_rx_byte(uint_fast8_t b) {
  uint8_t byte = b;
  ipc_pipe_write(&rx_pipe, &byte, 1);
  // wake_cb = process_ipc_wake → process_poll(&shell_proc.base)
}
```

### 7.4 Standard event reference

| Event | Value | When sent | `data` payload |
|---|---|---|---|
| `PROCESS_EVENT_NONE` | `0x00` | Never sent; used as queue sentinel. | `NULL` |
| `PROCESS_EVENT_INIT` | `0x01` | First poll-pass visit after [registration](#64-process_new). Reserved to the scheduler. | `NULL` or `struct process_args` |
| `PROCESS_EVENT_POLL` | `0x02` | The poll pass delivers this before queued events. | `NULL` |
| `PROCESS_EVENT_EXIT` | `0x03` | Scheduler cleanup step. An explicit post to a live process is an ordinary event and requires a handler. | `NULL` during cleanup |
| `PROCESS_EVENT_ERROR` | `0xFF` | Sent to the logger by `process_log()` for every log entry. | `struct error_info *` |
| `PROCESS_EVENT_MSG` | `0x96` | Directed message, including [direct routes](messages.md#direct-routes). | `const ipc_msg_t *` for direct routes, otherwise application-defined |
| `PROCESS_EVENT_PIPE` | `0x44` | Pipe data ready notification (`EVENT_PIPE_READY`). | `ipc_pipe_t *` |

### 7.5 Custom events

```c
#define EVT_SENSOR_READY   0x10
#define EVT_CMD_PARSE_DONE 0x11
#define EVT_DISPLAY_UPDATE 0x12

// Post a custom event with a typed payload:
static sensor_reading_t reading = { .temp = 245, .hum = 68 };
process_post(&display_proc.base, EVT_SENSOR_READY, &reading);
```

Define your own events as `uint8_t` constants above `0x10` to avoid collisions with the reserved range.

### 7.6 Per-process inbox (`PROCESS_CONF_EVENT_INBOX`)

Each private inbox has `PROCESS_CONF_INBOX_SIZE` slots (default 4) and
leaves one empty. Directed posts use the inbox first, overflowing to
the shared ring. Each turn checks inboxes in priority order before that
ring. A continuously replenished inbox can delay other inboxes and the
ring, even though polling alone cannot starve queued events.

```c
// Enable in protoduino-config.h:
#define PROCESS_CONF_EVENT_INBOX  1
#define PROCESS_CONF_INBOX_SIZE   8   // tune to your burst rate
```

> **MEMORY COST** — Each inbox slot costs `sizeof(process_event_t) + sizeof(process_data_t)` bytes. On AVR that is 3 bytes/slot. An eight-slot inbox costs 24 bytes plus two one-byte indices per process on AVR.

---

### 7.7 Message subscriptions

Include [sys/ipc_messages.h](../src/sys/ipc_messages.h) for a producer
with multiple independent readers. Enable the adapter across the whole
build. Both transports work with `PROCESS_CONF_PIPELINES=0`.

| Path | Producer | Consumer | Under pressure |
|---|---|---|---|
| [Shared channel](messages.md#shared-channels) | `ipc_publish(channel, message)` | On `PROCESS_EVENT_POLL`, try `ipc_receive(&delivery)`. Use the message and call `ipc_release(&delivery)`. | A blocked publication has no partial deliveries. Retry on the producer's next poll. |
| [Direct route](messages.md#direct-routes) | `ipc_send(producer, message)` | On `PROCESS_EVENT_MSG`, read the immutable descriptor in `data`. | One directed post per route. Check the accepted and rejected counts. |

A shared reader keeps one zero-initialized `ipc_delivery_t` in its
process instance. The poll carries no payload. Several publications can
coalesce into a single poll, and the same process might also have pipe
work. Handle one message per turn. Release schedules another poll if
more work remains. The cursor rotates between subscribed sources.

When a process exits, the scheduler removes its subscriptions after its
last cleanup turn and before its storage becomes reusable. The channel
retains a reader's outstanding loan if the producer exits first.
[Ownership rules](messages.md#ownership-and-cost) cover pause, restart
and cancellation. See [RP2 delivery](rp2.md) for cross-core behavior.

---

## 8. IPC Pipes

Pipes provide a **byte-stream channel** between two processes (or between an ISR and a process). A pipe is a fixed-size ring buffer (`ipc_pipe_t`) with an optional wake callback that fires when the pipe transitions from empty to non-empty.

### 8.1 Pipe architecture

```mermaid
sequenceDiagram
    participant ISR as UART ISR
    participant pipe as ipc_pipe (rx_pipe)
    participant wake as process_ipc_wake()
    participant sched as process_run()
    participant proc as Process (shell)
    participant tx as ipc_pipe (tx_pipe)
    participant dev as Serial device

    ISR->>pipe: ipc_pipe_write(&rx_pipe, &byte, 1)
    pipe->>wake: wake_cb(ctx) — pipe was empty
    wake->>sched: process_poll(&shell_proc.base)
    Note over sched: next scheduler turn
    sched->>proc: PROCESS_EVENT_POLL
    proc->>pipe: PROCESS_PIPE_READ(buf, 1, &n)
    pipe-->>proc: byte data
    proc->>tx: PROCESS_PIPE_WRITE_ATOMIC(response, len)
    tx->>sched: poll serial device on first byte
    sched->>dev: PROCESS_EVENT_POLL
    dev->>tx: peek and discard accepted bytes
    alt bytes remain
        dev->>ISR: arm refill callback
        ISR->>sched: poll serial device when TX ring drains
    end
```

Set `serial_process0_proc.baud` after `process_new()` and before the
first `process_run()`. Registration clears the instance. Its default
TX pipe holds 95 bytes and the 64-byte driver ring holds 63. Once the
pipe accepts a burst, the device can finish it without a tick or a
second application write. Keep interrupts enabled while waiting for
the UART. If the pipe cannot accept the entire write, the producer
still needs to resume for the remaining bytes. See the [serial TX
checks](optimization-campaign.md#13-serial-tx-without-a-tick).

### 8.2 Declaring and initialising pipes

Keep pipe storage alive while any process or ISR can access it. The
serial device embeds both buffers in its persistent singleton. A
shorter-lived process can use storage declared at file scope.

```c
// Declare at file scope:
static uint8_t    rx_buf[64];
static ipc_pipe_t rx_pipe;

static uint8_t    tx_buf[64];
static ipc_pipe_t tx_pipe;

// Initialise in setup() before starting the process:
ipc_pipe_init(&rx_pipe, rx_buf, sizeof(rx_buf),
              process_ipc_wake, &shell_proc.base);
ipc_pipe_init(&tx_pipe, tx_buf, sizeof(tx_buf),
              tx_wake_cb, NULL);
```

### 8.3 Attaching pipes to a process

Use `PROCESS_SET_PIPEIN` and `PROCESS_SET_PIPEOUT` inside the thread body after `PROCESS_BEGIN()`. These macros set the pipe pointers on `pt_process` directly — no global variable required.

```c
PROCESS_THREAD(shell, ev, data) {
  shell_t *self = PROCESS_SELF(shell);
  PROCESS_BEGIN();

  PROCESS_SET_PIPEIN(&rx_pipe);   // read from UART RX
  PROCESS_SET_PIPEOUT(&tx_pipe);  // write to UART TX

  // Now use PROCESS_PIPE_* macros...
  PROCESS_END();
}
```

### 8.4 Pipe read / write macros

| Macro | Description |
|---|---|
| `PROCESS_PIPE_AVAILABLE()` | True if the input pipe has at least one byte ready. |
| `PROCESS_PIPE_SPACE()` | True if the output pipe has space for at least one byte. |
| `PROCESS_PIPE_READ(buf, max, &n)` | Read up to `max` bytes into `buf`. Stores actual count in `n`. Yields if no data. |
| `PROCESS_PIPE_WRITE_ATOMIC(buf, len)` | Write `len` bytes atomically (all or nothing). Yields until space is available. |
| `PROCESS_PIPE_WRITE(buf, len)` | Write `len` bytes, yielding between chunks as needed. |
| `PROCESS_PIPE_WRITE_BATCH(buf, len)` | Optimised batch write — best for large blocks. |

### 8.5 Complete pipe echo example

```c
PROCESS_THREAD(echo, ev, data) {
  echo_t *self = PROCESS_SELF(echo);
  PROCESS_BEGIN();

  PROCESS_SET_PIPEIN(&rx_pipe);
  PROCESS_SET_PIPEOUT(&tx_pipe);

  while (1) {
    PROCESS_WAIT_EVENT_UNTIL(
        ev == PROCESS_EVENT_POLL || ev == PROCESS_EVENT_INIT);

    while (PROCESS_PIPE_AVAILABLE()) {
      uint8_t ch;
      size_t  n;
      PROCESS_PIPE_READ(&ch, 1, &n);
      if (n == 0) break;
      PROCESS_PIPE_WRITE_ATOMIC(&ch, 1);  // echo back
    }
  }

  PROCESS_END();
}
```

### 8.6 `process_ipc_wake`

A ready-made wake callback for `ipc_pipe_init()`. Calls `process_poll(ctx)`. Pass `&my_proc.base` as `ctx`. ISR-safe.

```c
ipc_pipe_init(&rx_pipe, rx_buf, sizeof(rx_buf),
              process_ipc_wake, &my_proc.base);
// Every ipc_pipe_write() that fills an empty pipe
// automatically wakes my_proc via process_poll.
```

---

## 9. Structured Logging

The scheduler includes a lightweight log sink. Register a logger process in `process_init()` and it will receive every log entry as a `PROCESS_EVENT_ERROR` event with a `struct error_info *` payload.

### 9.1 Log flow

```mermaid
sequenceDiagram
    participant proc as Any Process
    participant log as process_log()
    participant pool as error_pool[]
    participant post as process_post()
    participant logger as Logger Process

    proc->>log: process_error(pt_process, ev, ERR_INIT_FAILED)
    log->>pool: rotate index, fill slot:\n{source, severity=6, event, error}
    log->>post: process_post(logger, PROCESS_EVENT_ERROR, &slot)
    Note over logger: next process_run() tick
    post-->>logger: PROCESS_EVENT_ERROR + error_info*
    logger->>logger: read severity/source/error\nprint to Serial / send upstream
```

### 9.2 Severity levels

| Function | Severity | Use for |
|---|---|---|
| `process_debug()` | 1 | Detailed trace output — disable in production |
| `process_flow()` | 2 | Control-flow checkpoints |
| `process_verbose()` | 3 | Verbose operational data |
| `process_info()` | 4 | Normal operational milestones |
| `process_warn()` | 5 | Unexpected but recoverable conditions |
| `process_error()` | 6 | Errors that affect functionality |
| `process_fatal()` | 7 | Unrecoverable errors — system must reset |

### 9.3 Calling the log functions

```c
PROCESS_THREAD(sensor, ev, data) {
  PROCESS_BEGIN();

  if (!sensor_init()) {
    process_error(pt_process, PROCESS_EVENT_ERROR, ERR_INIT_FAILED);
    PROCESS_EXIT();  // triggers PT_FINALLY cleanup
  }

  process_info(pt_process, PROCESS_EVENT_INIT, 0);
  PROCESS_END();
}
```

### 9.4 Writing a logger process

```c
PROCESS_DEFINE(logger, "logger", 0,  // priority 0 = highest
  /* no user fields needed */
);
PROCESS_INSTANCE(logger, logger_proc);

PROCESS_THREAD(logger, ev, data) {
  PROCESS_BEGIN();
  while (1) {
    PROCESS_WAIT_EVENT_UNTIL(ev == PROCESS_EVENT_ERROR);
    struct error_info *e = (struct error_info *)data;
    Serial.print(PROCESS_NAME_STRING(e->source));
    Serial.print(" sev=");
    Serial.println(e->severity);
  }
  PROCESS_END();
}

// In setup():
process_init(&logger_proc.base);
process_new(&process_type_logger, &logger_proc);
```

> **POOL SIZE** — Log entries use a rotating pool of `PROCESS_CONF_ERROR_POOL_SIZE` slots. If the logger is slow and logs arrive in bursts, old entries are silently overwritten. Tune `PROCESS_CONF_ERROR_POOL_SIZE` in `protoduino-config.h`.

---

## 10. Pools & Multiple Instances

Most embedded applications run one static instance of each process type. When you need multiple instances — multiple serial ports, multiple sensor nodes — use `PROCESS_POOL`.

### 10.1 `PROCESS_POOL`

Declares a static array of N instances plus an inline allocator `pool_name_alloc()`. Freeing is **automatic**: when `process_destroy()` finishes its cleanup phase, the scheduler sets the state back to `PROCESS_STATE_NONE`, making the slot available again on the next `pool_name_alloc()` call.

```c
PROCESS_DEFINE(sensor, "sensor", 3,
  uint8_t  pin;
  uint16_t last_reading;
);

PROCESS_POOL(sensor, sensor_pool, 4);  // 4 concurrent sensors

void add_sensor(uint8_t pin) {
  sensor_t *s = sensor_pool_alloc();
  if (!s) return;  // all slots busy

  // process_new: zero-inits, copies metadata, registers the instance
  struct process *p = process_new(&process_type_sensor, s);
  if (p) {
    s->pin = pin;  // set before INIT event is processed
  }
}
```

### 10.2 Pool lifecycle

```mermaid
stateDiagram-v2
    direction LR
    [*] --> NONE : static initialisation\n(all slots start here)
    NONE --> INIT : process_new() /\nprocess_start()
    INIT --> RUNNING : first dispatch
    RUNNING --> CALLED : thread yields\n(PROCESS_WAIT_*)
    CALLED --> RUNNING : process_run()\nnext event/poll
    CALLED --> EXITING : process_destroy()
    RUNNING --> EXITING : exit, error or cancellation
    EXITING --> EXITING : cleanup yields
    EXITING --> NONE : cleanup finishes
    RUNNING --> NONE : PT_FINALIZED
    NONE --> [*] : slot available\nfor pool_alloc()
```

### 10.3 Identifying instances

Because every instance of the same type shares the same `thread` pointer, you cannot use that to distinguish them. Use a user field or compare `struct process *` pointers directly.

```c
// Find a specific sensor instance by pin:
sensor_t *find_sensor(uint8_t pin) {
  for (uint8_t i = 0; i < 4; i++) {
    if (sensor_pool[i].base.state != PROCESS_STATE_NONE
        && sensor_pool[i].pin == pin)
      return &sensor_pool[i];
  }
  return NULL;
}
```

### 10.4 Priority ordering

Processes are inserted into a singly-linked list sorted by `prio` (lower numeric = higher priority). Equal priorities are stable: they run in insertion order.

| Priority | Typical use |
|---|---|
| `0` | Critical drivers: logger, watchdog |
| `1` | Hardware interrupt handlers, UART drivers |
| `2` | Protocol processing, shell |
| `3` | Sensor readers, application logic |
| `4+` | Background tasks, telemetry, display updates |

---

## 11. Configuration Reference

Set overrides in `src/protoduino-config.h` or pass the same definitions to
every file in the build. Scheduler defaults live in [process.conf.h](../src/sys/process.conf.h)
and subscription defaults in [ipc.conf.h](../src/sys/ipc.conf.h).

The shared queue, enabled inboxes and cross-core mailboxes use byte
indices. Each ring accepts 1–256 slots, with one slot reserved to
distinguish a full ring from an empty one. Use at least two slots to
queue an event. A one-slot shared queue still permits INIT, polls and
cleanup.

| Knob | Default | Memory impact | Description |
|---|---|---|---|
| `PROCESS_CONF_EVENT_QUEUE_SIZE` | `4` (`3` on small AVR) | `5 bytes × N` on AVR | The ring has `N - 1` usable entries. |
| `PROCESS_CONF_ERROR_POOL_SIZE` | `4` | `4 bytes × N` | Rotating error_info pool. Increase if your logger can be slow. |
| `PROCESS_CONF_MAX_ARGS` | `4` | `2 + 2×N bytes` | Depth of `process_args_t argv[]`. |
| `PROCESS_CONF_EVENT_INBOX` | `0` | `0` or `2 + 3×INBOX_SIZE` per process on AVR | Per-process inbox. Enable for lower directed-message latency. |
| `PROCESS_CONF_INBOX_SIZE` | `4` | see above | Inbox depth per process. Active only when `EVENT_INBOX=1`. |
| `PROCESS_CONF_PIPELINES` | `1` | `6 bytes` per process | Enable IPC pipe fields. Set to `0` to strip pipes entirely. |
| `PROCESS_CONF_PIPELINES_MAX_STAGES` | `3` | compile-time only | Maximum stages in a pipeline chain. |
| `PROCESS_CONF_NO_PROCESS_NAMES` | *(undef)* | ~20 bytes flash saved per process | Define to strip PROGMEM name strings. |
| `IPC_CONF_CHANNELS` | `0` | One pointer per registry entry | Maximum number of bound or draining channels. Each sketch declares its own rings. |
| `IPC_CONF_SUBSCRIBERS` | `4` | One pointer per reader slot per channel | Set to 1–8. Each slot identifies a different consumer. |
| `IPC_CONF_ROUTES` | `0` | Two pointers per entry | Total number of direct producer/consumer pairs. |

### 11.1 Minimal-footprint configuration

```c
// src/protoduino-config.h  — for a deeply constrained sensor node
#define PROCESS_CONF_NO_PROCESS_NAMES  1   // strip name strings (~20B/process)
#define PROCESS_CONF_PIPELINES         0   // strip pipe fields (6B/process)
#define PROCESS_CONF_EVENT_INBOX       0   // no per-process inbox
#define PROCESS_CONF_EVENT_QUEUE_SIZE  4   // minimum queue
#define PROCESS_CONF_ERROR_POOL_SIZE   2   // minimum error pool
```

### 11.2 High-throughput configuration

```c
// src/protoduino-config.h  — for a system with heavy inter-process messaging
#define PROCESS_CONF_EVENT_QUEUE_SIZE  16
#define PROCESS_CONF_ERROR_POOL_SIZE   8
#define PROCESS_CONF_EVENT_INBOX       1
#define PROCESS_CONF_INBOX_SIZE        8
#define PROCESS_CONF_PIPELINES         1
```

---

## 12. Migration Guide (v1 → v2)

All changes are source-compatible unless marked **breaking**.

| Old (v1) | New (v2) | Breaking? |
|---|---|---|
| `PROCESS(name, c, p)` | Unchanged. Still works. | No |
| `process_start(&name, NULL)` | `process_new(&process_type_name, &name)` for a fresh `PROCESS()` instance. | Use the descriptor on first registration. |
| `process_exit(p)` | `process_destroy(p)` — old name kept as a `#define` alias. | No (alias provided) |
| `PROCESS_BEGIN()` with `struct pt *` | `PROCESS_BEGIN()` with `struct process *` — macro references `&pt_process->pt` internally. | No (transparent) |
| `static` locals in thread body | Fields in `PROCESS_DEFINE`, accessed via `PROCESS_SELF(name)`. | Manual refactor needed |
| Pipeline macros using `process_current->` | Pipeline macros now use `pt_process->` directly. | No (transparent) |

### Step-by-step migration of a single process

1. Wrap any `static` locals that survive yields into a `PROCESS_DEFINE` field block.
2. Add `type_t *self = PROCESS_SELF(name);` as the first line inside the thread body.
3. Replace all references to those static locals with `self->field`.
4. Register fresh `PROCESS_INSTANCE(name, instance)` storage with `process_new(&process_type_name, &instance)`.
5. Replace `process_exit(p)` with `process_destroy(p)` (or leave as-is — the alias handles it).

---

## 13. Internals for Maintainers

This chapter documents the internal design of `process.c` for anyone working on the scheduler itself.

### 13.1 Static storage map

| Variable | Type | Purpose |
|---|---|---|
| `events[]` | `process_event_entry[QUEUE_SIZE]` | Global ring buffer. Entries: `(dest, ev, data)`. |
| `event_head` | `process_num_events_t` | Index of the next slot to write. Advances on enqueue. |
| `event_tail` | `process_num_events_t` | Index of the next slot to read. Advances on dequeue. |
| `process_list` | `struct process *` | Head of the priority-sorted intrusive linked list. |
| `poll_requested` | `volatile uint8_t` | Requests a pass over starts, polls and cleanup. |
| `process_error_logger` | `struct process *` | Logger sink registered in `process_init()`. |
| `error_pool[]` | `struct error_info[POOL_SIZE]` | Rotating pool of log entries posted to the logger. |
| `error_pool_idx` | `uint8_t` | Monotonically incrementing index; wraps mod `POOL_SIZE`. |

### 13.2 Process lifecycle state machine

```mermaid
stateDiagram-v2
    direction TB

    [*] --> NONE : static / memset init

    NONE --> INIT : process_start() or process_new()

    INIT --> RUNNING : first dispatch

    RUNNING --> CALLED : thread returns PT_YIELDED\nor PT_WAITING

    CALLED --> RUNNING : process_run() dispatches\nnext event or poll\n→ call_process()

    CALLED --> PAUSED : process_pause()
    PAUSED --> CALLED : process_resume()
    PAUSED --> EXITING : process_destroy()
    INIT --> EXITING : process_destroy()
    CALLED --> EXITING : process_destroy()
    RUNNING --> EXITING : exit, error or cancellation
    EXITING --> EXITING : cleanup yields
    EXITING --> NONE : cleanup finishes
    RUNNING --> NONE : PT_FINALIZED
```

### 13.3 `call_process` internals

The scheduler sets `process_current` around the call to the thread.
It leaves the process in `EXITING` during cleanup. Other calls run in
`RUNNING`.

| Thread result | Ordinary call | Cleanup call |
|---|---|---|
| Waiting or yielded | Return to `CALLED`, or arm cleanup after a self-cancellation | Request the next cleanup step without resetting the continuation |
| Exited, ended or error | Arm `PT_FINAL` and request cleanup | Release the instance |
| Finalized | Release the instance | Release the instance |

A returned error triggers a best-effort post to the configured logger
before cleanup or release. `PROCESS_RAISE` first returns `PT_WAITING`
with a poll pending. The scheduler has no extra test on ordinary waits.
Self-cancellation delays `PT_FINAL` until the thread returns because
the yield itself can still write the continuation.

```mermaid
flowchart TD
    dispatch["Call the thread"] --> result{"Waiting or yielded?"}
    result -- yes --> cleaning{"Already in cleanup?"}
    cleaning -- yes --> resume["Poll again at the saved continuation"]
    cleaning -- no --> cancelled{"Cancelled itself?"}
    cancelled -- no --> ready["Return to CALLED"]
    cancelled -- yes --> arm["Arm PT_FINAL and request a poll"]
    result -- no --> finished{"Finalized or finishing cleanup?"}
    finished -- yes --> release["Unlink and release the instance"]
    finished -- no --> arm
```

### 13.4 `do_poll` and `do_event` ordering

The scheduler clears `poll_requested` before the sweep. A process that
polls itself will get another turn, and `do_event` still runs this turn.
An ordinary poll and a broadcast both save the successor before calling
the current thread, which can unlink itself. Destruction of another
process schedules its cleanup. It skips any later ordinary delivery and
can begin cleanup on this pass if the sweep has yet to reach it.

Unlinking can scan the process list and the local event ring. The ring
scan moves surviving entries towards the snapshotted head in reverse
order, preserving FIFO order. An interrupt may still append beyond that
snapshot. Only the final tail update and release of the slot need to
run together with interrupts masked. On two cores, unlink also
[cancels pending mail](rp2.md#both-cores) for the retiring address.
An overlapping send can defer release without repeating cleanup.

### 13.5 Atomicity model

| Operation | Protection | Reason |
|---|---|---|
| `enqueue_event_nolock()` | `CC_ATOMIC_RESTORE()` | ISR may call `process_post` concurrently |
| Ring pop in `do_event()` | `CC_ATOMIC_RESTORE()` | ISR may enqueue while main loop dequeues |
| Inbox push/fallback | Same `CC_ATOMIC_RESTORE()` block as fallback | Ensures a post lands in exactly one of inbox or queue |
| `process_poll()` | A local flag or remote mailbox | Multiple requests for one process coalesce into one poll |

### 13.6 `process_unlink` vs `process_destroy`

```mermaid
sequenceDiagram
    participant user as User Code
    participant pub as process_destroy()
    participant sched as call_process()
    participant internal as process_unlink()

    user->>pub: process_destroy(&p)
    pub->>pub: set EXITING, arm PT_FINAL, request poll
    loop once per poll pass until cleanup finishes
        sched->>sched: call_process(p, PROCESS_EVENT_EXIT, NULL)
    end
    sched->>internal: process_unlink(p)
    internal->>internal: retire remote mail, unlink and cancel directed events
    internal->>internal: set state to NONE
    Note over user: p is now a free pool slot
```

### 13.7 Error pool rotation

The rotating error pool is a circular array of `PROCESS_CONF_ERROR_POOL_SIZE` entries indexed by `error_pool_idx++`. When the pool is full, new entries **silently overwrite** the oldest. This is intentional: the pool is sized to handle a burst of log entries between logger ticks. If entries are being lost, increase `PROCESS_CONF_ERROR_POOL_SIZE` or give the logger process a higher priority (lower `prio` number).

### 13.8 Files that must not be changed

| File | Reason |
|---|---|
| `lc-switch.h` | Upstream protothread lc implementation. Changes break `PT_BEGIN`/`PT_END`/`PT_YIELD`. |
| `pt.h` | Upstream protothread macros. Changing breaks the protothread ABI. |
| `process.conf.h` | Only provides defaults. User overrides in `protoduino-config.h` must remain valid. |
| `types.h` | Shared type definitions used across the entire codebase. |

---

## Appendix A — Complete API Quick-Reference

### Declaration macros

| Macro | Description |
|---|---|
| `PROCESS_DEFINE(name, caption, prio, ...)` | Declare a process type with user fields in `...`. |
| `DEVICE_DEFINE(name, caption, prio, ...)` | Same, but singleton: only one instance at a time. |
| `PROCESS(name, caption, prio)` | Zero-field shorthand: `PROCESS_DEFINE` + `PROCESS_INSTANCE`. |
| `DEVICE(name, caption, prio)` | Zero-field singleton shorthand. |
| `PROCESS_INSTANCE(type, var)` | Declare one static instance of a type. |
| `PROCESS_POOL(type, pool, N)` | Declare N static instances + inline allocator. |
| `PROCESS_EXTERN(name)` | Forward-declare a process defined in another file. |

### Thread body macros

| Macro | Description |
|---|---|
| `PROCESS_THREAD(name, ev, data)` | Open the thread function body. |
| `PROCESS_SELF(name)` | Cast `pt_process` to `process_name_t *`. |
| `PROCESS_BEGIN()` | Open protothread — must be the first statement. |
| `PROCESS_END()` | Close protothread — process finalises when reached. |
| `PROCESS_EXIT()` | Early exit — runs `PT_FINALLY` cleanup. |
| `PROCESS_WAIT_EVENT()` | Yield unconditionally. |
| `PROCESS_WAIT_EVENT_UNTIL(c)` | Yield and retry until `c` is true. |
| `PROCESS_SPAWN(child, thread)` | Run a child and propagate returned errors. |
| `PROCESS_RAISE(err)` | Request a poll and defer error handling. |
| `PROCESS_CATCH(err)`, `PROCESS_CATCHANY()` | Handle a specific code or all remaining errors. |
| `PROCESS_RETHROW()` | Return the caught error to the scheduler. |
| `PROCESS_FINALLY()` | Begin cleanup. |
| `PROCESS_CURRENT()` | Returns the currently-running `struct process *`. |

### Scheduler functions

| Function | Description |
|---|---|
| `process_init(logger)` | Initialise scheduler. `logger` may be `NULL`. |
| `process_start(p, args)` | Register an already configured instance. Returns 1 or 0. |
| `process_new(type, storage)` | Zero-init storage, copy metadata, then start. |
| `process_destroy(p)` | Initiate orderly shutdown (runs `PT_FINALLY`). |
| `process_run()` | Handle pending mail, one poll pass and up to one queued event. Call from `loop()`. |
| `process_is_idle()` | Check whether this core has work pending. |
| `process_poll(p)` | Request `PROCESS_EVENT_POLL` — ISR-safe. |
| `process_post(p, ev, data)` | Enqueue event atomically — ISR-safe. |
| `process_post_from_isr(p, ev, data)` | Identical to `process_post`; ISR call-site alias. |
| `process_lookup_n(segment, len)` | Find first process matching RAM name fragment. |

### Message subscriptions

The [message guide](messages.md) shows build flags and working examples.

| Function | Purpose |
|---|---|
| `ipc_bind(channel, producer)` | Bind one static channel to its live source. |
| `ipc_subscribe(producer, reader, policy)` | Connect an active pair with `IPC_ALL`, `IPC_LATEST`, `IPC_DROP` or `IPC_DIRECT`. |
| `ipc_unsubscribe(producer, reader)` | Remove the pair. Release any borrowed message first. |
| `ipc_subscriber(producer, index, &policy)` | Enumerate current readers from index zero. Returns `NULL` at the end. |
| `ipc_publish(channel, message)` | Publish an immutable reference. Check for `IPC_PUBLISHED` explicitly. |
| `ipc_receive(&delivery)` | Borrow the current reader's next available message. |
| `ipc_release(&delivery)` | Return the loan from that same process. |
| `ipc_in_use(channel, message)` | Check whether any pending or borrowed slot still refers to this descriptor. |
| `ipc_send(producer, message)` | Attempt one queued post for each direct route and return the counts. |

### Logging functions

| Function | Severity |
|---|---|
| `process_debug(src, ev, code)` | 1 — debug |
| `process_flow(src, ev, code)` | 2 — flow |
| `process_verbose(src, ev, code)` | 3 — verbose |
| `process_info(src, ev, code)` | 4 — info |
| `process_warn(src, ev, code)` | 5 — warn |
| `process_error(src, ev, code)` | 6 — error |
| `process_fatal(src, ev, code)` | 7 — fatal |

### Pipeline macros (requires `PROCESS_CONF_PIPELINES > 0`)

| Macro | Description |
|---|---|
| `PROCESS_SET_PIPEIN(pipe)` | Attach input pipe to this process. |
| `PROCESS_SET_PIPEOUT(pipe)` | Attach output pipe to this process. |
| `PROCESS_PIPEIN()` | Returns the attached input `ipc_pipe_t *`. |
| `PROCESS_PIPEOUT()` | Returns the attached output `ipc_pipe_t *`. |
| `PROCESS_PIPE_AVAILABLE()` | True if input pipe has data. |
| `PROCESS_PIPE_SPACE()` | True if output pipe has space. |
| `PROCESS_PIPE_READ(buf, max, &n)` | Read up to `max` bytes; yields if empty. |
| `PROCESS_PIPE_WRITE_ATOMIC(buf, len)` | Write `len` bytes atomically; yields for space. |
| `PROCESS_PIPE_WRITE(buf, len)` | Write with per-chunk yields. |
| `PROCESS_PIPE_WRITE_BATCH(buf, len)` | Optimised batch write. |
| `process_ipc_wake(ctx)` | Wake callback for `ipc_pipe_init()` — calls `process_poll(ctx)`. |

---

*Protoduino Process Scheduler · Developer & Maintainer Reference · v2.0*
