# One producer, several message consumers

| Choose | Build flags for two listeners | What happens when a listener falls behind |
|---|---|---|
| [Shared channel](#shared-channels) | `-DIPC_CONF_CHANNELS=1 -DIPC_CONF_SUBSCRIBERS=2` | Each listener has a policy. The producer can wait for room without spinning. |
| [Direct routes](#direct-routes) | `-DIPC_CONF_ROUTES=2` | Each recipient needs a free event slot. The producer gets counts of accepted and rejected posts. |

Both features are off by default. They can run separately or together.
Neither adds a field to `struct process` or requires byte pipelines.
The interactive shell itself uses pipes.

## Try it in the shell

The [message shell](../examples/5-systems/45-messages/45-messages.ino) has
a simulated thermometer and two independent consumers. Build the whole
library and sketch with the same flags. In the Arduino IDE, change the
defaults in [ipc.conf.h](../src/sys/ipc.conf.h) or use build-wide flags.
A define local to a sketch cannot enable the scheduler cleanup hook.

```sh
bash tools/build_sketch.sh atmega328p 16000000 \
  examples/5-systems/45-messages/45-messages.ino \
  -DIPC_CONF_CHANNELS=1 -DIPC_CONF_SUBSCRIBERS=2
```

Open the shell at 115200 baud with CR or LF line endings. Each byte sent
to `temp` requests one reading. Both consumers share the same UTF-8 bytes.

```text
join screen serial:0
join log serial:0
sub temp screen latest
sub temp log all
ipc
write temp x
stop log
write temp xyz
cont log
unsub temp screen
write temp x
ipc
```

The first `ipc` includes these four links, along with the shell's own
serial connections.

```text
temp => screen latest
temp => log all
screen > serial:0
log > serial:0
```

The first request prints `S21°C` and `L21°C`. The two-slot channel fills
while the logger is paused. The producer waits on its third request and
continues when the logger returns a slot. The last request prints only
`L21°C`. In `ipc`, `screen > serial:0` is still connected. The message
link `temp => screen latest` is gone. `unjoin` only affects pipes.

Use `sub <producer> <consumer> [mode]` and `unsub <producer> <consumer>`
in [mod/shell.h](../src/mod/shell.h). Spell both commands in full.
A read-only monitor lists connections but rejects changes. The PC port
protocol on ATtiny is separate. Only connect processes written to handle
the chosen message format. A byte filter cannot consume a notification.

## Shared channels

`IPC_CONF_CHANNELS` sets the number of registry entries (0–255, default
0). Each channel has room for `IPC_CONF_SUBSCRIBERS` readers (1–8,
default 4). A channel belongs to one producer. Different producers may
share a consumer. Declare `IPC_CHANNEL(name, depth)` at file scope, with
1–255 usable slots. The sketch owns all storage.

```cpp
#include <sys/ipc_messages.h>

IPC_CHANNEL(temperature, 2);
static char text[] = "21°C";
static const ipc_msg_t sample = {1, 1, {text}};

// After process_new(), using the three struct process pointers
bool connect_readers(struct process *sensor, struct process *screen, struct process *log)
{
  return ipc_bind(&temperature, sensor)
      && ipc_subscribe(sensor, screen, IPC_LATEST)
      && ipc_subscribe(sensor, log, IPC_ALL);
}
```

Bind once and check each result. A failed operation leaves previous
connections in place. Duplicate subscriptions and self-links fail.
A new reader starts with the next publication. To change policy, release
any loan, unsubscribe, then subscribe again.

| Mode | On publication |
|---|---|
| `all` / `IPC_ALL` (default) | Keep the entire unread FIFO. A full ring blocks the next publication for everyone. |
| `latest` / `IPC_LATEST` | Replace unread entries with the new one. Useful for displays. |
| `drop` / `IPC_DROP` | Keep a FIFO up to the ring depth. On wrap, overwrite the oldest unread entry. |

All modes protect a borrowed message. If the next slot is held, even
a lossy subscriber can cause backpressure. Keep loans short.

* In the producer, call `ipc_publish(&temperature, &sample)`. Test the
  exact result. `IPC_PUBLISHED` wakes subscribers via `process_poll`.
  `IPC_WOULD_BLOCK` leaves every reader untouched. Keep the pending input
  and retry on the next poll. The scheduler wakes the producer when space
  returns. `IPC_NO_READERS` retains nothing. `IPC_INVALID` indicates a bad
  argument, excessive argument count or inactive producer.
* Give each consumer one zero-initialized `ipc_delivery_t` in its process
  record. On `PROCESS_EVENT_POLL`, call `ipc_receive(&self->delivery)`.
  On success inspect `self->delivery.channel` and the read-only
  `self->delivery.message`, then call `ipc_release(&self->delivery)` once
  from that same process. Keep the record across turns. It rotates between
  sources and release requests another poll if more work remains.
* A poll can mean several things. Handle one message per turn and return
  to the scheduler. Pausing an `all` subscriber retains its backlog.
  Resuming requests a poll. Ordinary queued events keep moving even when
  the channel is full.

For example, this consumer counts type 1 messages from the thermometer.
It releases every borrowed message, including any it ignores.

```cpp
PROCESS_DEFINE(counter, "counter", 3, ipc_delivery_t delivery; uint16_t count;);

PROCESS_THREAD(counter, ev, data)
{
  (void)data;
  process_counter_t *self = PROCESS_SELF(counter);
  if (ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
  if (ev == PROCESS_EVENT_POLL && ipc_receive(&self->delivery)) {
    if (self->delivery.channel == &temperature && self->delivery.message->type == 1)
      ++self->count;
    ipc_release(&self->delivery);
  }
  return PT_WAITING;
}
```

### Ownership and cost

Each slot stores a pointer to an existing `ipc_msg_t`, one pending mask
and one loan mask. There are no per-reader copies or heap allocations.
The channel and its slots need sketch lifetime. Keep the descriptor and
all argument storage immutable and valid until the last reader releases
them. A single owner can check `ipc_in_use(&temperature, &sample)`
before reusing a pool entry. Check every channel that references it.
Never forward a temporary buffer, a pipe span that is about to be
discarded, or storage that a restarting process will clear.

Unsubscribing cancels unread entries and fails while that reader holds a
loan. The scheduler detaches a reader after its final cleanup turn.
When a producer exits, unread entries are cancelled. Existing loans stay
pinned until release or reader exit. Rebinding that channel must wait
until then. No subscription follows a restarted process.

The process adapter uses the shared lock on RP2 and interrupt protection
on AVR. Call it from process or setup code. Keep the configured bounds
small. Publication visits the readers and, for `latest`, the ring.
Receive and release can scan the configured channels and slots. A custom
`PROCESS_CONF_WAKE` must only signal the scheduler and never re-enter IPC.

## Direct routes

Use the [ATtiny notification sketch](../examples/6-attiny/54-notify/54-notify.ino)
when the data is a small, permanent notification and the normal scheduler
queue is sufficient. This works on a larger board too.

```sh
bash tools/build_sketch.sh attiny25 8000000 \
  examples/6-attiny/54-notify/54-notify.ino \
  -DIPC_CONF_ROUTES=2 -DIPC_MSG_MAX_ARGS=1 \
  -DPROCESS_CONF_NO_PROCESS_NAMES=1 -DPROCESS_CONF_PIPELINES=0
```

`IPC_CONF_ROUTES` reserves a global table of producer/reader pairs
(0–255, default 0). Each entry costs two pointers (4 bytes on AVR, 8 on
RP2). In a mixed build, `IPC_CONF_ROUTES + IPC_CONF_SUBSCRIBERS` must
fit in 255. A direct producer needs no channel, loan record or binding.

```cpp
#include <sys/ipc_messages.h>

static const ipc_msg_t ready = {1, 0, {NULL}};

// Call once after starting the three processes.
bool connect_outputs(struct process *source, struct process *led, struct process *enable)
{
  return ipc_subscribe(source, led, IPC_DIRECT)
      && ipc_subscribe(source, enable, IPC_DIRECT);
}

ipc_send_result_t notify_outputs(struct process *source)
{
  return ipc_send(source, &ready);
}
```

In the consumer, check `ev == PROCESS_EVENT_MSG` and treat `data` as a
`const ipc_msg_t *`. Use immutable descriptors and arguments with sketch
lifetime. The scheduler stores only the pointer. There is no release step.
For the example above, a reader can simply test `data == &ready`.

* With `ipc_send_result_t sent = notify_outputs(source)`,
  `sent.accepted` counts posts admitted to an inbox, event queue or
  cross-core mailbox. `sent.rejected` counts failures, including a full
  queue or a reader already paused. Both counts are zero for no routes.
  Avoid retrying the whole send after a partial success. That would
  duplicate the message for successful recipients.
* Unsubscribing or exiting removes future routes. An accepted event can
  still arrive after the producer exits or the connection is removed.
  Pausing or destroying the destination before dispatch can discard it.
  Use a shared `all` subscription when a pause must preserve the backlog.
* In the shell, `sub src dst direct` selects this transport. Omitting the
  mode selects `direct` in a routes-only build and `all` whenever channels
  are enabled. A pair can have only one subscription. `ipc_send` targets
  direct routes and `ipc_publish` targets the bound channel. Use the
  corresponding call in the producer. The shell cannot add sending code
  to a process that only writes bytes.

## Transport for a future topic broker

[sys/ipc_ring.h](../src/sys/ipc_ring.h) works without a registered process
or a scheduler. `IPC_RING(name, depth)` allocates 1–255 slots. A caller
assigns each reader one bit, serializes access and handles wakeups.
The same add, publish, receive, release and remove operations implement
all three delivery policies.

A broker can subscribe to multiple producers using one delivery cursor,
map a numeric topic to a ring, and advance a bounded number of deliveries
per turn. Keep the upstream loan until the outgoing references are gone,
or use an independently owned immutable payload. Finish one operation
before entering another shared lock. Topic lookup and broker scheduling
remain future work. The [forwarding test](../tools/tests/ipc_messages.c)
verifies that two downstream readers share the same pointer and the
upstream slot stays protected until both release it.

## Reproduce the checks

Run `bash tools/test_ipc_messages.sh host` for the C and C++ ring tests,
the shell parser and the scheduler. Add `avr` and `rp2` for the simulator
checks. Set `PROTOSIM` if the executable is outside
`../protosim/bin/protosim`. The [RP2 build](rp2.md) also needs the Pico SDK
and Arm toolchain. See the [measured sizes, stack usage and scheduler times](library-campaign.md#11-and-11a-evidence-13-december-2026).

## Numeric topics

[49-topics](../examples/5-systems/49-topics/49-topics.ino) uses two publishers
and three readers. Compile every translation unit with
`-DIPC_CONF_BROKER=1 -DIPC_CONF_CHANNELS=3 -DIPC_CONF_SUBSCRIBERS=3`.
Include `mod/broker.h`, create a broker with `process_new` and let it
receive INIT to bind its own output. The broker is off by default.

1. Bind one shared channel for each publisher. Use `ipc_subscribe` to
   make the broker a reader of each channel. Choose `IPC_ALL` to retain
   every queued message.
2. Call `ipc_subscribe_topic(&router.base, &display.base, 7)` or enter
   `topic broker display 7` on a writable shell. A reader selects one
   `ipc_msg_t.type` from 0 to 255 per broker. Use `ipc` to inspect links
   and `unsub broker display` to remove one. Ordinary unfiltered subscriptions
   to the broker are refused. Do not chain brokers or create cycles.
3. Readers use the same `ipc_receive` and `ipc_release` calls as before.
   The broker holds one upstream loan across all matching deliveries.
   A slow reader therefore delays the next message, including other topics.
   Choose separate brokers when they need independent progress.

`IPC_CONF_BROKER_BUDGET` limits newly scheduled deliveries per poll from
1 to 8, default 1. Readers added during delivery wait for the next message.
Unsubscribing cancels undispatched work. A held loan must first be released
or the reader must finish cleanup. Broker cleanup waits for outstanding
loans. Keep all channel, process and message storage alive until cleanup
finishes.
