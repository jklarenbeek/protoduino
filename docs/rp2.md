# The RP2040 and RP2350

protoduino runs on the RP2040 (Raspberry Pi Pico) and builds for the RP2350
(Pico 2, its Arm cores). The platform files are in `src/cpu/rp2/`; a sketch
for an AVR runs there unchanged when it uses the portable parts, and prints
the same bytes: `tools/test_rp2.sh` runs fifteen examples on an ATmega328P and
on an RP2040 in protosim and compares their output byte for byte, and the
timer example line for line (its lines count passes through a busy loop,
which a faster chip makes more of).

## Building

**Arduino IDE and PlatformIO.** With the
[arduino-pico](https://github.com/earlephilhower/arduino-pico) core
(`architectures=avr,rp2040` in `library.properties`, `[env:pico]` in
`platformio.ini`). Every file under `src/` is compiled there, and a file for
another platform compiles to nothing. *Not tried with arduino-pico itself
yet*: the builds of this repository use the Pico SDK alone.

**The Pico SDK alone.** `tools/build_rp2.sh` does for an RP2040 or RP2350 what
`tools/build_sketch.sh` does for an AVR: the sketch as C++, a stand-in for an
Arduino core (`tools/core-rp2/`: `micros()`, `millis()`, `delay()`,
`random()`, `setup()` and `loop()`, and `setup1()` and `loop1()` for core 1),
and the library.

```bash
PICO_SDK_PATH=~/pico-sdk tools/build_rp2.sh rp2040 examples/5-systems/40-shell/40-shell.ino
/path/to/protosim/bin/protosim tools/out/40-shell-rp2040.elf        # the shell on /tmp/simavr-uart0
PICO_SDK_PATH=~/pico-sdk bash tools/test_rp2.sh                    # the tests
```

`WARN=1` builds the library with `-Wall -Wextra -Wcast-align` and shows its
warnings.

## Memory diagnostics

Include [`<sys/mem.h>`](../src/sys/mem.h) and store `free_mem()` in an
`int32_t`. With the Pico SDK newlib interface it gives the unused span in
bytes from the current heap break to the linker symbol `__StackLimit`.
The default link puts the two stacks in separate scratch banks. A local
variable on either stack would give the wrong upper bound.

Call from the foreground while neither core nor interrupts can allocate.
Newlib's `_sbrk(0)` can write back its current break. Check for
`FREE_MEM_UNAVAILABLE` (−1) before converting the result to an unsigned
value. That covers builds without the SDK newlib interface and invalid
breaks. Zero means the gap is exhausted. The result excludes reusable
blocks below the break and says nothing about either stack's high-water
mark. See the [measurements](optimization-campaign.md#heap-gap-and-module-budgets).

## What runs where

| Part | RP2040 | RP2350 | How |
|---|---|---|---|
| Protothreads, scheduler, events, errors | tested | single-core scheduler tested | portable |
| `free_mem()` with Pico SDK newlib | tested | tested with polled UART | single-core snapshot while allocation is idle |
| IPC pipes and pools | tested | tested | `CC_ATOMIC_SHARED()` protects transfers and free-list changes across cores. |
| [Message subscriptions](messages.md) | tested | tested | Shared channels and direct routes ran together under mailbox pressure at five core scheduling ratios. |
| Timers, the tick (`TICK_SOURCE_CLOCK`) | tested | builds | the 1 MHz timer (`time_us_32()`) |
| Idle: `PROCESS_SLEEP_WAIT` | tested: the shell is asleep 99.7% | builds | WFE until an interrupt, an event or an alarm at the next tick; `process_poll()` and `process_post()` send an event (SEV), which is latched |
| Idle: `PROCESS_SLEEP_DEEP` | not ported | not ported | dormant needs the clocks set up again after the wake, and cannot be tested in protosim: the build stops with an error |
| `TICK_SOURCE_WATCHDOG` | not ported | not ported | an AVR's watchdog interrupt: the build stops with an error |
| UART 0 and 1, `sys/serial`, the serial process | UART0 RX, timeout and TX tested | UART0 shell and tick-free TX tested | The PL011 interrupt refills the 32-byte FIFO. A pending TX pipe wakes the device when the software ring drains. |
| utf8, mcurses, ANSI parser, TUI | tested | builds | portable; `PROGMEM` and `pgm_read_*` are plain reads (`cc.h`) |
| Shell, monitor | tested over the pseudo terminal | shell prompt and `ps` tested | portable |
| Modules ticker, upper, smooth, limit, curve | tested | builds | portable |
| blink | tested | builds | a GPIO, GP25 by default (`BLINK_CONF_GPIO`) |
| sense, vcc | tested with `--adc` | builds | the ADC: inputs 0 to 3 on GP26 to GP29, 4 the temperature sensor; the supply is VSYS / 3 on GP29 of a Pico board |
| A scheduler on each core | Nine interleavings and shell tested | Mailbox reuse and shared pool tested | Enable `PROCESS_CONF_CORES 2` across the build. |
| Settings (EEPROM) | not ported | not ported | there is no EEPROM; a flash sector would do, when something on the RP2040 needs it |
| Flash loader, slots, bootrom, ELF modules | not ported | not ported | they write AVR flash and relocate AVR code |
| Port (`mod/port.h`) | not ported | not ported | its requests carry 16-bit addresses |
| Serial line on two pins (`softserial`) | not needed | not needed | the chip has two UARTs |
| pwm, pulse, keeper, record | not ported | not ported | ATtiny modules: timer 1, INT0, EEPROM |
| Examples 41, 42, 50 to 53 | | | ATtiny and the flash loader |
| Examples 09, 13 | | | Arduino IDE only, on any target (`usleep`, `Stream`) |

**The RP2350** remains experimental. `tools/test_rp2.sh` builds the shell,
TUI and both multicore examples for this target. `bash tools/test_utf8.sh rp2`
also runs the text fixtures on the Cortex-M33. Use a Protosim build with
the Thumb return and paired-store fixes. `bash tools/test_process_lifecycle.sh rp2`
checks the single-core scheduler, [pipe transfers](optimization-campaign.md#pipe-and-port-measurements)
and dual-core mailbox reuse on both chips. With Protosim 08c, `40-shell`
answers `ps` on both chips under Linux and Windows under Wine. Use
Protosim `1ae51bb` or later for the RP2350
[pool stress test](optimization-campaign.md#rp2350-pool-stress-test).
It models competing exclusive byte stores in SRAM.

For the [display tests](optimization-campaign.md#rp2350-terminal-rendering)
use a Protosim build that passes the RP2350 `halfword_multiply.elf` and
`layout_ops.elf` probes. Run `bash tools/test_tui.sh rp2` to compare
all eleven screens against full redraws and check that both chips send
the same bytes in each mode.

Run `bash tools/test_serial_tx.sh rp2` to check a slow UART with no
tick. Both targets drain the entire burst and return to sleep. For
[timing measurements](optimization-campaign.md#rp2-serial-recheck)
use a Protosim build that passes `uart_tx_irq.elf` on both chips.
Older builds can repeatedly enter the handler with a full FIFO.

## Windows UART

The [Windows build of Protosim](https://github.com/jklarenbeek/protosim/blob/main/WINDOWS.md)
can run the same Pico SDK ELF file. Run `--help` and check for Bramble.
From the Protoduino directory, start the simulator with the RP2040 shell
built above. The example assumes sibling checkouts.

```powershell
..\protosim\bin\protosim.exe tools\out\40-shell-rp2040.elf --wait-tcp
```

In another terminal, substitute the printed port if 4000 is busy.

```powershell
node tools\talk.mjs --port tcp://127.0.0.1:4000 ps mods "run 2" "join upper serial:0" "write upper hello" expect:HELLO
```

The connection uses raw TCP on loopback. `--wait-tcp` holds the first
instruction until the terminal connects. Stop the simulator with Ctrl+C.
The host tools can also connect from Linux to a Windows build under Wine.
The `--sim` option launches a Unix PTY and still requires Linux or macOS.
For headless tests use `--uart0-in-file` and `--uart0-out` on Protosim
directly. These options bypass the interactive listener.

## Both cores

With `PROCESS_CONF_CORES 2` each core runs a scheduler of its own: the same
`process_loop()` in `loop()` on core 0 and in `loop1()` on core 1 (as in the
arduino-pico core; `tools/core-rp2` does the same).

```cpp
void setup(void)  { process_init(&shell_proc.base); /* the processes of core 0 */ }
void loop(void)   { process_loop(); }
void setup1(void) { process_init(NULL); process_new(&process_type_upper, &upper_proc); }
void loop1(void)  { process_loop(); }
```

- **A process belongs to the core that starts it**, and only that core runs
  it and writes its state.
- **`process_post()` and `process_poll()`** for the other core go through
  a ring with one writer and one reader. The sender disables interrupts
  during the write and uses SEV to wake a core waiting in WFE. Each
  `process_run()` reads up to the head it saw on entry, so a busy sender
  cannot hold up local polls and events indefinitely. An event for a
  live process waits if its local queue is full. A full mailbox rejects
  a post with `0`. Its default 16 entries provide 15 usable slots.
  RP2 allocates only the two directions that carry traffic. Configure
  `PROCESS_CONF_MAILBOX_SIZE` from 1 to 256, allowing one extra slot
  beyond the number of messages that need to wait.
- **Polls and destruction under pressure.** When the ring is full,
  `process_poll()` and `process_destroy()` set separate request bytes in
  the target process. The owner checks these on the next pass, even if an
  older event is blocked. Repeated requests coalesce and destruction wins
  over a poll. Only the addressed process is affected. Pause, resume and
  connection requests still require a free entry.
- **Storage reuse.** Before checking a destination, the sender announces
  its address until it has finished publishing. During [cleanup](scheduler.md#65-process_destroy)
  the owner closes the destination. If a send to it is in flight, release
  waits for another turn without spinning or running cleanup again.
  The owner cancels every queued operation for that address up to the
  observed mailbox head with interrupts enabled. The sender does constant
  work even in an ISR.
- **Caller ownership.** Stop new sends, detach external wake callbacks
  and wait for the owner to report `PROCESS_STATE_NONE` before recycling
  storage. A saved raw pointer used after reuse names the new instance.
  The scheduler discards cancelled messages without freeing their payloads.
  Keep pointed-to data and pipes alive while in use and arrange reclamation
  with the receiver.
- **A broadcast** (`process_post(NULL, ...)`) reaches the processes of the
  core that posts it: each core has its own tick.
- **[Message subscriptions](messages.md)** can target readers on either
  core. Register each endpoint after its owner starts it. A shared
  publication keeps the message in the ring and sends a poll to each
  reader. Even with a full mailbox, the remote poll can coalesce. A
  direct post needs a mailbox slot for each remote reader. Inspect
  `ipc_send_result_t.rejected` before assuming all posts were queued.
  The [two-core test](../tools/tests/ipc_cores.ino) exercises both paths
  with one usable mailbox slot. Run `bash tools/test_ipc_messages.sh rp2`
  to repeat it on RP2040 and RP2350 in Protosim.
- **`process_next()`, `process_lookup()` and `process_reader()`** see the
  processes of both cores: `ps` in the shell lists them all.
- **Pipes and pools** use `CC_ATOMIC_SHARED()` to disable interrupts on
  the calling core and acquire the SDK's `PICO_SPINLOCK_ID_OS2` lock
  (default 15). The SDK uses the SIO on RP2040 and a byte in memory on
  RP2350. A memory barrier precedes publication of an index.
- **The log** (`process_warn()` and the rest) is kept per core.
- **`process_connect()` and `process_disconnect()`** for a process of the
  other core also go through the mailbox. Only the owner applies pipe
  changes. For device input, it installs the wake target on delivery.
  A rejected or cancelled request leaves the previous wake target intact.
- **The shell's `run`** starts a module on the shell's core; a sketch puts a
  module on core 1 by starting it in `setup1()`.
- **A remote `write`** queues the shell's reply and prompt together
  with the complete input to the other core. If either pipe lacks
  room for its part, the shell answers `?` and sends no input. The
  reply needs eight free bytes and `upper` accepts up to seven input
  bytes when empty. See [paired writes](ipc.md#publishing-to-two-pipes-together).
- `PROCESS_CONF_CORES` must be the same in every file of the build: set it
  in `src/protoduino-config.h` or as a build flag (`-DPROCESS_CONF_CORES=2`),
  not in the sketch alone. With one core, an AVR build is byte for byte the
  same as without this code.

**Tested on simulated RP2040.** The `examples/8-multicore/61-cross-core` sketch sends 3000
numbers from core 0 to core 1 as events and as messages from a pool of four,
and core 1 sends each back through a pipe, under nine orders of the two
cores. The `--core-skew` ratios range from 64:1 to 1:64. Every count and
sum is right. `60-two-cores` runs the shell's steps of `40-shell` with
the modules on core 1. Simultaneous execution still needs a board test.

Found by the orders: a process that waits for room in a pipe with
`PROCESS_WAIT_EVENT()` takes the next event and loses it. The sink of the
example writes as much as the pipe takes and never waits for room.

## Differences from an AVR

- **Time.** The clock counts microseconds as `micros()` does on an AVR; the
  tick is the same 16 ms.
- **Sleep.** Nothing wakes an RP2040 by itself, as timer 0 of an Arduino
  core wakes an AVR every millisecond: the idle wait sets an alarm for the
  next tick.
- **Interrupts.** `CC_ATOMIC_RESTORE()` holds off the interrupts of one core.
  What both cores share takes more than that (above).
- **The UART handlers** are protoduino's (`irq_set_exclusive_handler`): an
  arduino-pico `Serial1` on the same UART cannot be used beside them, as
  `USE_ARDUINO_HARDWARESERIAL` is the choice on an AVR.
- **`uart0` and `uart1`** are macros of the Pico SDK; protoduino's functions
  `uart0_open()` and so on are made from the bare words, so `cpu/rp2/uart.h`
  puts the macros away while it declares them (`push_macro`).
- **`char` is unsigned** on Arm and signed on an AVR; the examples print the
  same bytes on both.
- **Alignment.** A Cortex-M0+ faults on an unaligned word access, where
  protosim does not: `ipc_pool_init()` refuses a buffer or a block size
  that is not aligned for a pointer on an Arm.
- **The RP2350's hardware spinlocks** are unsafe (erratum RP2350-E2):
  `CC_ATOMIC_SHARED()` takes the SDK's spin lock, which is a lock in memory
  there and the SIO's spinlock on an RP2040.
- **`uint_fast8_t` is four bytes** on Arm: two places mixed it with `uint8_t`
  (`ringb8_init()` and the receive callback of the serial process), both
  fixed.

## Found on the way

These were wrong on the AVR too, and show more on a faster chip:

- `timer_diff()` took a clock that had not moved since `timer_set()` for one
  that had gone all the way round, and the timer expired at once. An AVR's
  `micros()` moves in steps of 4 us and never met it; a 125 MHz RP2040 reads
  its 1 us clock twice in the same microsecond. It subtracts unsigned now,
  which is right across the wrap too (it was one off there).

- A process that reads its input pipe with `PROCESS_WAIT_EVENT_UNTIL` takes
  one byte per event, and the pipe wakes its reader only when it goes from
  empty to not empty: "HELLO" came out of `upper` as "H", and "ELLO" only after
  the next command. The modules and examples wait with the new
  `PROCESS_WAIT_UNTIL`, which lets go only when the pipe is empty.
- The receive callback of the serial process returned nothing where `bool`
  is expected: a byte could also land in the ring buffer of the driver.
- `12-sys-uart-echo` printed nothing on an AVR: its flag, set in the receive
  interrupt, was not `volatile`.
- `04-pt-finally-basic` declared an initialised local that a protothread case
  label jumps over: C++ allows that only with `-fpermissive`, which the AVR
  core of the Arduino IDE passes and the RP2040 builds do not.
