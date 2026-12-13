# Protoduino Unified IPC Layer

Use a pipe for a byte stream and a message when each item has a type
and arguments. The [subscription guide](messages.md) shows how to
connect one producer to multiple consumers in the shell.

| Need | API | Delivery |
|---|---|---|
| UART, text or binary stream | [Pipes](#2-streaming-pipes) | One reader consumes bytes from a ring. `join` selects a pipe destination. |
| A single directed event | [`process_post`](scheduler.md#7-events--polling) | The event holds a caller-owned pointer. Check the return value. |
| Several readers with independent backlogs | [Shared channels](messages.md#shared-channels) | One immutable reference per slot. Each reader chooses `all`, `latest` or `drop`. |
| Small, permanent notifications | [Direct routes](messages.md#direct-routes) | One directed event per recipient. Check how many posts succeeded. |

[sys/ipc.h](../src/sys/ipc.h) provides descriptors, fixed-size pools and
pipes. [sys/ipc_ring.h](../src/sys/ipc_ring.h) adds a standalone message
ring. The optional [process adapter](../src/sys/ipc_messages.h) handles
subscription lookup, wakeups and cleanup. Both channel and direct-route
support are disabled by default.

## 1. Message IPC

An `ipc_msg_t` describes a message. The sender chooses how to deliver it
and owns the descriptor and the data it points to.

### 1.1 Message structure

```c
typedef struct ipc_msg {
    uint8_t type;                         // application-defined message type
    uint8_t argc;                         // number of valid argv entries
    void *argv[IPC_MSG_MAX_ARGS];         // lightweight arguments (pointers only)
} ipc_msg_t;
```

Set `IPC_MSG_MAX_ARGS` consistently across the build. Its default is four.
The first `argc` entries are valid. Keep those objects alive and unchanged
as long as any reader may still use the descriptor.

### 1.2 Message pools

For a known number of outstanding messages, a fixed-size pool can supply
descriptors without using the heap. Static descriptors work too.

```c
struct ipc_pool {
    void    *free_list;     // simple free-list stack
    uint8_t *buffer;        // contiguous block of memory
    size_t   block_size;
    uint16_t n_blocks;
    uint16_t free_count;
};
```

A pool can hold messages, buffers or other fixed-size descriptors.

Use a typed array to keep each block aligned for the free-list pointer,
including on RP2. Each block needs room for at least one pointer.

```c
#include <sys/ipc.h>

static struct ipc_pool pool;
static ipc_msg_t pool_buffer[8];

int setup_pool(void)
{
    return ipc_pool_init(&pool, pool_buffer, sizeof(pool_buffer[0]), 8);
}
```

Check for `ERR_SUCCESS` before using the pool.

Allocate a descriptor in the producer and handle an empty pool.

```c
ipc_msg_t *m = ipc_msg_alloc_from_pool(&pool);
if (!m) return;  // skip this sample
```

Return the block once every user has finished with it. For shared
channels, check [`ipc_in_use`](messages.md#ownership-and-cost) on each
channel carrying the descriptor. Direct routes use permanent storage.

```c
ipc_msg_free_to_pool(&pool, m);
```

Allocation and release protect the free list with `CC_ATOMIC_SHARED()`.

Both operations take constant time after the pool has been initialized.

### 1.3 Initializing messages

Initialize a descriptor before publishing it. These helpers copy pointers.

```c
ipc_msg_init(m, type, argc, argv);
```

You can also set arguments individually after initialization.

```c
ipc_msg_set_arg(m, 0, pointer);
ipc_msg_set_arg(m, 1, pointer);
```

For a fixed notification, use static storage.

```c
static char text[] = "21°C";
static ipc_msg_t sample = {1, 1, {text}};
```

Post a pointer with `process_post(target, PROCESS_EVENT_MSG, &sample)`.
The scheduler does not free the message or its arguments. Keep them
valid until consumed. If the destination can be destroyed, arrange
for cancellation before releasing or reusing its storage. The scheduler
can discard undelivered events when the destination exits.

---

## 2. Streaming Pipes

A pipe holds bytes in caller-supplied storage. It can wake a reader when
an empty ring receives data.

```c
typedef struct ipc_pipe {
    uint8_t     *buf;
    size_t       size;
    size_t       head;      // writer
    size_t       tail;      // reader
    ipc_wake_cb_t wake_cb;
    void        *wake_ctx;
} ipc_pipe_t;
```

### 2.1 Wake callbacks

The writer calls the wake callback in its own context. If an ISR can
write to the pipe, choose an ISR-safe callback.

```c
typedef void (*ipc_wake_cb_t)(void *ctx);
```

With scheduler pipelines enabled, pass the built-in callback.

```c
ipc_pipe_init(
    &pipe,
    pipe_buffer,
    sizeof(pipe_buffer),
    process_ipc_wake,
    (void *)reader_process
);
```

The scheduler provides `process_ipc_wake` when pipelines are enabled.
It polls the reader once when an empty pipe gains data. Reading bytes
does not generate a notification for a blocked writer. If a reader
yields with data left, or a writer must retry when the device frees
space, arrange another turn. For example, the
[ATtiny port](../src/mod/port.h) polls itself while its device drains
a reply. A slow or disconnected device may need a driver notification
or timeout to avoid keeping the CPU awake.

---

### 2.2 Writing to a pipe

```c
size_t written = ipc_pipe_write(&pipe, data, len);
```

Characteristics:

* Never blocks
* Writes as much as fits
* Copies the accepted bytes into the ring
* If pipe transitions from **empty → non-empty**, the wake callback fires

A short return leaves the remaining bytes with the caller. A ring of
size N holds N − 1 bytes. Each read or write copies at most two spans.
After a wrap the second span starts at zero, so its length gives the
new index directly. Even for a non-power-of-two ring the copy needs
no division. `IPC_CONF_FAST_BYTE=1` also specializes one-byte writes.
Measure both settings on the linked sketch.

### Publishing to two pipes together

Use `ipc_pipe_write_pair(a, first, n, b, second, m)` when a reader
of the second pipe can immediately produce output on the first.
The [two-core shell](rp2.md) uses it to queue its reply before a remote
filter can write to the same terminal.

Both pipes must be distinct and live, and both lengths must be
positive. If either write cannot fit, the function returns `false`
without modifying either pipe. On success it appends both spans while
holding the shared lock, then releases the lock before invoking the
empty-to-nonempty callbacks in argument order. Keep both pipes and
their callback contexts alive until the call returns. Keep these
writes short because both copies share one critical section.

---

### 2.3 Reading from a pipe

```c
uint8_t buf[32];
size_t n = ipc_pipe_read(&pipe, buf, sizeof(buf));
```

Reads up to requested bytes
(returns 0 if empty).

### Borrowing bytes in place

A single consumer can inspect the next contiguous part of the ring directly.

```c
const uint8_t *data;
size_t available = ipc_pipe_peek(&pipe, &data);
if (available) {
    size_t used = consume(data, available);
    ipc_pipe_discard(&pipe, used);
}
```

Keep `used` between zero and `available`. At wraparound, peek again for
the second part. The producer may append while the consumer is reading.
The tail protects the borrowed bytes from reuse until discard. No lock is
held during `consume`. Do not read, clear or reinitialize this pipe or
allow another consumer to intervene during the borrow. Release the span
before yielding. The [regex module](regex.md) uses this contract.

---

### Pipes in a standalone protothread

A `struct ipc_pt` contains both pipe descriptors. Initialize them using
`ipc_pipe_init(PT_STDIN(&pt), ...)` and
`ipc_pipe_init(PT_STDOUT(&pt), ...)` with separate backing buffers.
`PT_PIPE_READ`, `PT_PIPE_WRITE` and `PT_PIPE_WRITE_BATCH` may yield.
Keep their data and lengths alive across calls. A batch waits for at most
the usable capacity of the ring. An atomic write must fit in that capacity,
which is the backing size minus one. The [process storage test](../tools/tests/process_storage.c)
exercises a four-byte ring with a payload spanning multiple turns.

### 2.4 Atomicity and ISR safety

Reads, writes, peek and discard use `CC_ATOMIC_SHARED()` for ring access.
On AVR it saves and restores interrupt state. On RP2 it also serializes
the cores with a spin lock. A wake callback runs outside the critical section.

---

## 3. Scheduler integration

Use `process_connect(writer, reader)` to select a pipe destination.
To add message subscribers, include `<sys/ipc_messages.h>` and enable
the corresponding [build flags](messages.md). Create the processes
before connecting them. Use the subscription API from setup or process
code. An interrupt can wake its producer with `process_poll()`.

| Operation | Shared channel | Direct route |
|---|---|---|
| Connect | Declare `IPC_CHANNEL(name, depth)`, bind the producer, then subscribe each reader. | Subscribe each pair with `IPC_DIRECT`. |
| Send | `ipc_publish(&name, &sample)` | `ipc_send(producer, &sample)` |
| Receive | On `PROCESS_EVENT_POLL`, try `ipc_receive(&delivery)`. | On `PROCESS_EVENT_MSG`, read `data` as a `const ipc_msg_t *`. |
| Lifetime | The consumer calls `ipc_release(&delivery)`. The owner can reclaim the descriptor after its last reference is gone. | Keep the descriptor and arguments immutable for the sketch lifetime. |

The [scheduler reference](scheduler.md#77-message-subscriptions) covers
coalesced polls, cleanup and concurrent pipe work. The shell uses
`>` for a pipe and `=>` for a message link. See the [walkthrough](messages.md#try-it-in-the-shell).

## 4. Return values and recovery

| Call | Result | Response |
|---|---|---|
| `ipc_msg_init` or `ipc_msg_set_arg` | `ERR_ARG_NULL` or `ERR_ARG_RANGE` | Check the descriptor and argument count or index. |
| `ipc_msg_alloc_from_pool` | `NULL` | Skip the sample or wait for a free block. |
| `ipc_pipe_init` | `ERR_ARG_INVALID` | Supply a pipe, a buffer and at least two bytes of capacity. |
| `ipc_pipe_write` | Byte count, possibly zero | Keep the unsent suffix if it must be retried. |
| `ipc_publish` | `IPC_PUBLISHED` | The ring now holds the reference. |
| `ipc_publish` | `IPC_WOULD_BLOCK` | Keep the pending input. Retry on the next producer poll. No reader received this attempt. |
| `ipc_publish` | `IPC_NO_READERS` or `IPC_INVALID` | Nothing was queued. Check subscriptions, producer lifetime and message arguments. |
| `ipc_send` | `accepted` and `rejected` counts | A partial send has already queued some events. Retrying the whole send can create duplicates. |

Compare the publication result with `IPC_PUBLISHED` explicitly. Several
other results are also nonzero. A queued event can be discarded if the
destination exits or pauses before dispatch.

## 5. Storage and bounded work

* A descriptor contains two bytes, any alignment padding and
  `IPC_MSG_MAX_ARGS` pointers. With four arguments, `sizeof(ipc_msg_t)`
  is 10 bytes on AVR and 20 on RP2. Initialization visits all argument
  slots. Payload bytes live separately.
* A pipe uses `sizeof(ipc_pipe_t)` plus its backing buffer. A buffer of
  N bytes holds N − 1 bytes. Copying a span takes time proportional to
  the bytes transferred.
* A shared channel uses `sizeof(ipc_channel_t)` plus one
  `sizeof(ipc_slot_t)` per slot. All slots are usable. Allow a pointer
  per registry entry and an `ipc_delivery_t` per consumer. Publication
  visits the reader table and scans the ring when any reader uses
  `latest`. Receiving and releasing may scan channels and slots.
* Direct routes reserve two pointers per configured pair. Sending scans
  the route table and attempts one post per matching pair. A burst needs
  enough free event slots or mailbox entries.

The [campaign measurements](library-campaign.md#11-and-11a-evidence-13-december-2026)
compare flash, static RAM and scheduler times for the same workload.

## 6. Ownership across turns

A pipe reader should finish with a borrowed span before yielding.
A shared message reader may retain a loan across turns, but it can hold up
the producer when the ring wraps. Avoid passing a borrowed pipe span
as a message argument. Use storage whose lifetime covers every reader.

For a fixed UTF-8 notification, use a static descriptor. For changing
samples, keep separate storage for every outstanding value. Reusing the
same argument buffer behind two descriptors can overwrite data that a
slow reader still needs.

## 7. Examples

* [45-messages](../examples/5-systems/45-messages/45-messages.ino) uses
  a two-slot channel, two subscribers and ordinary serial output pipes.
* [54-notify](../examples/6-attiny/54-notify/54-notify.ino) uses two direct
  routes and the existing ATtiny event queue.
* [61-cross-core](../examples/8-multicore/61-cross-core/61-cross-core.ino)
  passes messages from a pool between RP2 cores.

### Bounded pipe reader

The example handles up to 16 bytes per poll. If more bytes remain it
requests another turn, since an already nonempty pipe receives no new
empty-to-nonempty notification. Supply `handle_byte` in the application.

```c
#include <sys/process.h>

void handle_byte(uint8_t byte);
PROCESS_DEFINE(uart_reader, "uart_reader", 3, ipc_pipe_t rx; uint8_t bytes[64];);

PROCESS_THREAD(uart_reader, ev, data)
{
    (void)data;
    process_uart_reader_t *self = PROCESS_SELF(uart_reader);
    if (ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
    if (ev == PROCESS_EVENT_INIT) {
        ipc_pipe_init(&self->rx, self->bytes, sizeof(self->bytes),
                      process_ipc_wake, pt_process);
        PROCESS_SET_PIPEIN(&self->rx);
    }
    if (ev == PROCESS_EVENT_POLL) {
        uint8_t buf[16];
        size_t n = ipc_pipe_read(PROCESS_PIPEIN(), buf, sizeof(buf));
        for (size_t i = 0; i < n; ++i) handle_byte(buf[i]);
        if (ipc_pipe_available(PROCESS_PIPEIN())) process_poll(pt_process);
    }
    return PT_WAITING;
}
```

Enable pipelines for this example. Start the reader and let it initialize
before connecting a writer. Detach writers and any interrupt callback
before reclaiming the reader's storage.
