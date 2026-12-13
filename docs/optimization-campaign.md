# Protoduino optimization campaign

## Router

Start from the current source, [scheduler](scheduler.md), [IPC](ipc.md)
and [RP2 port](rp2.md). The historical PD numbers refer to the findings
in Protosim's `documents/report/part3.html`. Use the companion
`documents/optimization-campaign.md` for simulator prerequisites.
The first measurement pass starts from `c45c9e9` on 12 December 2026.

Take the first ready work order. Reproduce the problem, add a test, change
the smallest shared layer that owns the behavior, and record target costs.
Keep project-specific features removable. Verify scheduler latency and
buffer ownership when a change touches IPC. Preserve work already present
in a developer's checkout.

| Order | Depends on | Status | Work and acceptance gate |
|---|---|---|---|
| 01 | Protosim 01–02 | Verified in simulation | Optimize UTF-8 count, validation and search. Check malformed input, all alignments, bounded reads, portable builds and native code on three targets. |
| 02 | None | Verified in simulation | Fit `50-port` below the first ATtiny85 slot. Install, retain and remove modules and test ATtiny25/45/85 examples. |
| 03 | None | Verified | Address PD18 and the size field of PD09. Check C and C++ builds, AVR limits with names on and off, larger host processes, inboxes, and batch writes through a four-byte ring. |
| 04 | Protosim 01 | Verified in simulation | Prevent duplicate bytes in the AVR TX path. Compare 1,024 binary bytes with interrupts on and off, with both IPC byte paths. Compare all 15 AVR and RP2040 example transcripts. |
| 05 | 03–04 | Verified in simulation | Resolve PD01 and PD02 in `src/sys/process.c`. Prove that a destroyed process reaches and repeats yielding cleanup without external traffic, and that unlinking one process cannot skip its successor during polling or broadcast. Test device lifetime, pool reuse, inboxes and cross-core destruction. |
| 06 | 05 | Verified in simulation | Bound event latency under continuous polling (PD14). Measure work per scheduler turn and verify a re-polling process cannot starve a queued event. Include idle and cross-core checks before changing defaults. |
| 07 | 03 | Verified in simulation | Complete PD09 for `free_mem`. Define a meaningful result for each supported target and test large gaps and unsupported heaps. Recheck RAM and stack budgets for module loading. Exclude fuse and EEPROM sections from sketch memory totals. |
| 08 | 01, 06 | Verified in simulation | Follow the [generated DFA campaign](regex.md#campaign-for-a-generated-dfa). Retain UTF-8 in the pipe. Compare flash, per-stream RAM, work bounds and longest observed scheduler turns with Thompson. Check interrupt polls during dispatch. |
| 09 | 01, 06 | Verified in simulation | Evaluate [optional screen diffs](#09-optional-screen-diffs) from the [TUI roadmap](tui-roadmap.md). Verify cell widths, partial UTF-8 at wraps, display equivalence and bytes sent. Existing sketches must still build without a screen buffer. |
| 10 | 01–04 | Simulated, board open | Compare [simulator estimates](#10-board-and-uart-comparison) to board counters on a larger AVR and RP2. Check RP2 concurrent execution, unaligned spans and UART latency under load. |
| 10a | 10 simulation, TUI 04 | Verified in simulation | Build the [UART and idle probes](#10a-avr-sketch-compatibility) with AVR GCC 7.3 and 15.3, compile the TUI examples and preserve RP2 frame output. |
| 11 | Protosim 03 | Verified under Wine | Connect the host tools over raw loopback TCP. Test binary frames, invalid endpoints and disconnects. Use `talk.mjs` to start `upper` on both the ATmega328P and RP2040 shell and check `HELLO`. |
| 12 | 05–06 | Verified in simulation | Resolve PD03 and PD04. Check [startup and reuse](#12-process-startup-and-mailbox-reuse) with full rings, pending broadcasts, early polls, remote mail and AVR module unloading. Keep ISR work bounded. |
| 13 | 06 | Verified in simulation | Resolve PD15. Send a [burst larger than the serial TX ring](#13-serial-tx-without-a-tick) to a slow UART with no tick. Require exact output, continued event progress and sleep after draining. |
| 13a | 12–13 | Verified in simulation | Keep the [remote shell reply](#13a-remote-shell-replies) together when the other core writes to the same terminal. Reject an oversized write without delivering a prefix. |
| 14 | 05–06 | Verified in simulation | Resolve PD21. Reach a [deferred error handler](#14-deferred-process-errors) without an external wake or application post. Verify the loader still reports refused modules. |

[TUI order 04](#tui-04-idle-frames) passed on ATmega2560, RP2040 and
RP2350. Protosim **08** restored RP2350 GPIO traces and core 0 edge
interrupts. [Library order 02](library-campaign.md#02-evidence-13-december-2026)
confirmed one press and release on all four targets. Protosim **08i**
now verifies PWM timing and reset on both RP2 targets.
[Library order 03](library-campaign.md#03-evidence-13-december-2026)
kept scheduler turns at or below 48 µs on AVR and 4 µs on RP2 with a
delayed fake I²C controller. Protosim **08g** now skips idle rounds
on RP2350. The 3,000-value `61-cross-core` workload at 1:64 retained its
UART bytes and 3,204.644 ms of simulated time on Linux and Windows under
Wine. [Library order 03b](library-campaign.md#03b-evidence-13-december-2026)
verified the SPI queue and GPIO traces on all four targets. Protosim **06**
verified AVR interrupt attribution and coverage on Linux and Windows under
Wine. [Library order 04](library-campaign.md#04-evidence-13-december-2026)
validated LF and CRLF records in place. Protosim **07** verified CLI and
MCP diagnostics. [Library order 05](library-campaign.md#05-evidence-13-december-2026)
recovered complete settings after 24 simulated brown-outs per host.
Protosim **10** verified three Linux packages and compared CLI and MCP
results on Linux and under Wine. [Library order 07](library-campaign.md#07-evidence-13-december-2026)
verified fixed-point PI control on seven simulated targets.
The [shell campaign](shell-campaign.md) passed SH01–SH10. Library
**06**, **08–10** and **11b** passed with simulated devices and input.
[TUI orders 05–07](tui-roadmap.md#05-to-07-terminal-canvas-and-pointer-checks)
passed the host, terminal and simulator checks. The remaining gates need
physical measurements for **10**, library **03a** and **03c**, and TUI **08**.
[Protosim 09](https://github.com/jklarenbeek/protosim/actions/runs/49136674441)
passed the AVR demo and 30 RP2 checks on native Windows Server 2025.
That run used Protosim's firmware examples. The Protoduino UART
comparison below used Linux and Wine.

The [library campaign](library-campaign.md) tracks new modules alongside
these orders. Its [ADC measurements](library-campaign.md#01-evidence-12-december-2026)
use the scheduler behavior verified in orders 05 and 06. Run
`bash tools/test_adc.sh avr rp2` to repeat the checks.

## 10 Board and UART comparison

This order shares a fixture with [TUI 08](tui-roadmap.md#5-implementation-tasks).
[board_uart.ino](../tools/tests/board_uart.ino) uses the normal serial device
process and a 40×12 buffered terminal. A separate observer must receive a
directed event on every renderer step, including every retry when the TX
pipe fills. The timer starts just before posting and stops in the observer.
The initial render sends 770 bytes, an unchanged frame sends zero, and
changing one digit sends seven. The checker excludes the three frame
markers and the measurement report from those counts.

Run these from the Protoduino root with the usual AVR and Pico SDK build
tools, Node.js, Python 3 and Protosim. Use a build with the
[RP2350 SRAM fix](https://github.com/jklarenbeek/protosim/commit/32f8039a80a8510dd6a96330a0d5c5ddf8718a42)
to load the Pico SDK stack on hosts with fortified memory checks.
The script writes the test ELFs and raw reference captures under
`tools/out`. It never flashes a board.

```sh
bash tools/test_board_uart.sh host avr rp2
BOARD_PEER=0 BOARD_RATES=115200 bash tools/test_board_uart.sh rp2
```

Select `atmega2560`, `rp2040` or `rp2350` to build one target. Supply
space-separated `BOARD_RATES` from 4800 to 1000000. In the filename,
`p1` runs a UTF-8 scan on the second RP2 core, and `p0` uses one core.
The foreground measures 32 rounds of length, validation and search at
each of four byte alignments. Both cores scan the same bytes in place.
The UART2 report identifies the MCU, configured clock and baud. It
samples the peer counter immediately around the scan batch. The previous
probe included rendering, so a peer running only during a UART stall
could pass. The checker used to accept an ATmega2560 recording against
an RP2040 single-core reference when both screens matched. It now
requires the same chip, clock, rate, core activity and terminal bytes.
The probe lives entirely under `tools` and adds no firmware dependency.

| Target | Baud | Flash / RAM B | Longest event delay µs | Scan batch µs | TX waits |
|---|---:|---:|---:|---:|---:|
| ATmega2560 | 9600 | 14838 / 4056 | 1864 | 13260 | 11912 |
| ATmega2560 | 115200 | 14838 / 4056 | 1880 | 13260 | 659 |
| ATmega2560 | 1000000 | 14840 / 4056 | 2468 | 13260 | 2 |
| RP2040 p1 | 9600 | 28488 / 5608 | 237 | 1328 | 99788 |
| RP2040 p1 | 115200 | 28488 / 5608 | 237 | 1328 | 8027 |
| RP2040 p1 | 1000000 | 28496 / 5608 | 238 | 1328 | 548 |
| RP2350 p1 | 9600 | 27352 / 5252 | 142 | 996 | 152835 |
| RP2350 p1 | 115200 | 27352 / 5252 | 142 | 996 | 12381 |
| RP2350 p1 | 1000000 | 27360 / 5252 | 143 | 996 | 1082 |
| RP2040 p0 | 115200 | 28264 / 5600 | 237 | 1327 | 8027 |
| RP2350 p0 | 115200 | 27136 / 5244 | 142 | 995 | 12381 |

All eleven simulated transcripts matched across Linux and Windows under
isolated Wine. The second core completed work in every p1 run. The TX
wait count measures retries in a continuously serviced loop. The largest
observed AVR delay was at 1 Mbaud, despite only two waits. The simulator
cannot establish a physical upper bound.

The original references used Protosim v1.0.8. After the SRAM fix, the
same eleven ELFs from Protoduino v0.0.13 produced byte-identical output
on Linux and under Wine 11.23. The [UART checker](../tools/board_uart.py)
reported zero change in event delay and scan time across all 22 replays.
These are simulator controls for the board comparison below.

### UART2 controls

The table above preserves the first run. With Protosim v1.0.10 the
UART2 probe retained every event delay, retry count and frame size.
RP2350 dual-core scans changed from 996 to 995 µs. Every other scan
time stayed the same. Both RP2 peers completed 32 passes during each
dual-core scan window, independent of baud. The eleven new transcripts
matched byte for byte on Linux and Windows under isolated Wine 11.23.
The same files passed the recorder through a pseudo-terminal.

| Target and clock | Flash B at 9600 / 115200 / 1000000 | Static RAM B |
|---|---|---:|
| ATmega2560 16 MHz | 14862 / 14862 / 14864 | 4068 |
| RP2040 125 MHz p1 | 28648 / 28640 / 28656 | 5608 |
| RP2350 150 MHz p1 | 27512 / 27512 / 27520 | 5252 |
| RP2040 125 MHz p0 | – / 28384 / – | 5600 |
| RP2350 150 MHz p0 | – / 27232 / – | 5244 |

### 10a AVR sketch compatibility

The [first cross-platform build](https://github.com/jklarenbeek/protosim/actions/runs/49146484104)
stopped at the UART sketch on Ubuntu 24.04. AVR GCC 7.3 rejected the
border initializer because it skipped the first member of the style.
The [idle benchmark](../tools/tests/tui_bench.ino) failed the same way.
Both sketches now zero-initialize a style and set its border separately.
Spelling out both fields in the compound literal cost eight additional
flash bytes on each RP2 at 115200 baud with Arm GNU 14.2.

On ATmega2560, AVR GCC 7.3 built the UART sketch at all three rates
in 15,346 bytes of flash and 4,090 bytes of static RAM. The maximum
event delays were 1,696, 1,712 and 2,280 simulated µs in ascending
baud order. AVR GCC 15.3 retained the sizes in the table above.
The three render steps sent 770, zero and seven bytes with both
compilers. Compare recordings with the matching build since timings
can change with the compiler.

With the same toolchains as v0.0.14, the eleven UART and twelve bus
model simulations matched the earlier output byte for byte. RP2040
and RP2350 retained the flash and RAM costs above. The buffered idle
frame on ATmega2560 sent zero bytes in 552 simulated µs with AVR GCC
7.3 and 504 µs with 15.3. The longest idle calls took 92 and 80 µs
respectively. Both builds passed all 19 robustness checks.

Run `bash tools/test_tui.sh avr` and `bash tools/test_board_uart.sh avr`
with each toolchain first on PATH. The
[guide check](../tools/tests/test_tui_examples.py) also compiles eight
layout examples. The process example keeps the large layout and render
queue outside the AVR process descriptor. Physical verification stays
in **10** and TUI **08**.

### Capture a board

Use the matching ELF and UART0 at the selected baud, 8N1 with no flow
control. Use an adapter compatible with the board and rate. With pyserial
installed, start the recorder and reset the board when it is listening.
Opening some serial adapters can reset the board. The recorder sends no
protocol bytes. Keep the raw file for the campaign evidence.

```sh
mkdir -p tools/out/measured
name=board_uart-rp2040-115200-p1.bin
python3 tools/board_uart.py "tools/out/$name" \
    --port /dev/ttyUSB0 --save "tools/out/measured/$name"
python3 tools/board_uart.py "tools/out/$name" --capture "tools/out/measured/$name"
# After collecting all eleven recordings
python3 tools/board_uart.py tools/out --matrix tools/out/measured
```

The [board verification campaign](board-verification.md) includes
offline HEX and UF2 conversion and checks a TX trace against every
8N1 character to measure the line rate. The
[checker](../tools/board_uart.py) compares the terminal bytes and
checks the frame order, declared rate, event counts and peer activity.
Real timings may differ. It reports both timing deltas. A pseudo-terminal
replay passed all eleven captures. Eight altered or incomplete recordings
failed, including a changed cursor address and malformed UTF-8.
The matrix checks the three rates on each target and the two RP2
single-core controls. It refuses missing files and a reference used as
its own capture. A copy can still pass. Keep the hardware setup and
recording source with the files. Older unlabelled reports can be read
individually. Rebuild both ends for a UART2 comparison.

**Next gate.** Record the board, clock, adapter and each measured delta.
Repeat at all three rates and compare single-core and dual-core runs on
RP2. Keep the original binary files separate from the references. Board
timing and physical line rates remain unverified.

## 14 Deferred process errors

On 13 December 2026 a process that called `PT_RAISE` with code 42
during INIT saved the handler and immediately went idle on all four
targets below. No tick or external event was available. Adding a manual
poll reproduced the [loader](../src/mod/loader.h) workaround and let
the handler run on the next pass. Without a finally block, rethrowing
made the raw catch-all run twice, first for 42 and again for the
cleanup code 255.

The [process macros](../src/sys/process.h) now provide
[`PROCESS_RAISE` and matching handlers](scheduler.md#56-deferred-errors).
The raise requests one coalescing poll without allocating an event.
`PROCESS_CATCHANY` excludes finalization. `PROCESS_SPAWN` requests a
visit for a direct child's deferred error or a returned error being
propagated to its parent. Ordinary child waits still sleep. Standalone
protothreads keep their original scheduling rules.

A trial check in every scheduler dispatch increased 512 ATmega328P
polls from 6,812 to 7,196 µs and overflowed the ATtiny45 by 20 flash
bytes. Keeping this work at the raise and spawn sites left the
ordinary scheduler timings and image sizes unchanged. The ATtiny25,
45 and 85 example images remained byte-identical. The loader adopted
the shared macros after the no-traffic checks passed. Rethrowing its
saved error reduced `42-shell-loader` from 8,696 to 8,688 flash bytes
on ATmega328P and from 8,892 to 8,884 on ATmega2560. Static RAM stayed
at 1,066 and 1,212 bytes respectively.

The [firmware](../tools/tests/process_turns.ino) checks three calls per
failure with `TEST_RAISE_TURNS=1`. INIT raises, the next poll catches
and rethrows once, then cleanup runs once and the scheduler sleeps.
The times sum the 192 calls, excluding registration. The results match
the manual poll control in time, flash and static RAM. The last column
comes from the separate default build with 512 turns of each kind.
To reproduce the stall, substitute `PT_RAISE(&pt_process->pt, 42)`
for `PROCESS_RAISE(42)` in the probe. For the control, request
`process_poll(pt_process)` just before the raw raise. These are
simulated µs and whole-sketch bytes with AVR GCC 15.3, Arm GNU 14.2,
Pico SDK 2.2.0 and local Protosim including **08h**.

| Target | 64 failures µs | Longest turn µs | Flash B | Static RAM B | Idle / poll / event µs |
|---|---:|---:|---:|---:|---:|
| ATmega328P | 2,868 | 20 | 2,468 | 128 | 1,640 / 6,812 / 8,156 |
| ATmega2560 | 2,924 | 20 | 2,618 | 128 | 1,700 / 7,068 / 8,352 |
| RP2040 | 341 | 2 | 9,372 | 1,652 | 168 / 811 / 1,028 |
| RP2350 | 230 | 2 | 8,752 | 1,288 | 116 / 526 / 683 |

Run the checks from the repository root with the toolchains on PATH
and `PICO_SDK_PATH` set.

```sh
bash tools/test_process_lifecycle.sh avr rp2
bash tools/test_process_storage.sh avr
bash tools/test_systems.sh
bash tools/test_loader_memory.sh
bash tools/test_rp2.sh
```

The [host tests](../tools/tests/process_lifecycle.c) cover a single
logger delivery, a full ring with another recipient making progress,
cancellation before catch, child wait and rethrow, and cleanup without
a finally block. The test runner now sets the actual depths for the
255 and 256 slot cases. All 22 host checks passed with address and
undefined-behavior sanitizers. Twelve extra `-O3 -flto` runs covered
ring sizes 4, 7, 9, 16, 255 and 256 with private inboxes off and on.

All 74 lifecycle, 6 storage, 33 AVR system, 3 loader memory and 39 RP2
checks passed. Both ATmega systems reported the refused transfer and
returned the line to the shell. The RP2040 display matched all eleven
reference frames and passed 19 robustness checks. The RP2350 test ran
the error probe and built the display demo. The [subsequent display
test](#rp2350-terminal-rendering) ran the demo through its final frame.

## 13 Serial TX without a tick

On 13 December 2026 a single 80-byte write to the serial device pipe
stopped at 63 bytes on all four targets. The 64-byte driver ring
reserves one slot. The pipe still held 17 bytes, so it could never
make another empty-to-nonempty transition on its own. The original
PD15 report used a smaller ring and stopped at 15 bytes.

The [serial device](../src/sys/process/serial_private.h) now borrows
contiguous spans from the pipe and releases only the bytes the UART
driver accepted. A visit can transfer at most the free space measured
on entry. When bytes remain, the [driver](../src/sys/serial/serial_private_impl.h)
temporarily redirects its existing TX callback and re-enables TX.
The first empty result restores the ordinary callback and requests one
device poll. This also handles a ring that drained before the callback
was installed and the synchronous FIFO fill on RP2. The ISR neither
copies pipe spans nor takes the IPC lock. A producer still has to
retry any bytes its original pipe write could not enqueue.

Run `bash tools/test_serial_tx.sh avr rp2` with Protosim `1ae51bb`.
The [firmware](../tools/tests/serial_tx.ino) uses 9,600 baud, no tick
and no RX traffic. The [test](../tools/test_serial_tx.sh) compares all
80 bytes, including UTF-8, NUL and 0xff, at the end marker and again
at 150 ms. A directed event must observe a backlog on the first turn.
The eight-byte ring case starts full with interrupts masked, wraps the
pipe and disables the fast IPC byte path. It must leave the scheduler
idle until the UART can make progress. A two-byte ring tests a single
usable slot. All 12 cases passed. After the last byte the CPU spent
at most another 0.023 simulated ms awake.

### Order 13 costs

The default-ring builds used AVR GCC 15.3 at 16 MHz and Arm GNU 14.2
with Pico SDK 2.2.0. Flash compares the original and fixed builds.
Static RAM stayed constant. For timing, a separate control added
`process_poll(pt_process)` whenever the original loop left a backlog.
Both timed builds delivered the exact burst. The incomplete original
is excluded from the time comparison.

| Target | Flash B before → after | Static RAM B | Last byte ms, poll → IRQ | Awake ms in 150 ms, poll → IRQ |
|---|---:|---:|---:|---:|
| ATmega328P | 3518 → 3612 | 511 | 90.848 → 90.840 | 19.673 → 1.935 |
| ATmega2560 | 3686 → 3784 | 511 | 90.851 → 90.843 | 19.720 → 2.013 |
| RP2040 | 10360 → 10600 | 2052 | 88.109 → 88.108 | 54.783 → 54.782 |
| RP2350 | 9716 → 9908 | 1688 | 88.060 → 88.059 | 54.730 → 54.729 |

The full-ring check also rejected the continuously polling control.
For a separate latency measurement leave Timer0 running on AVR, time
the first `process_run()` after the burst with `micros()` and print
the saved value after 110 ms. The same 80 bytes arrived in both builds.
The turn including the directed event fell from 768 to 260 µs on
ATmega328P and from 800 to 260 µs on ATmega2560. On both RP2 chips
the turn took 33,338 and 33,339 µs respectively for polling and refill.
A separate interrupt counter showed frequent UART0 handler entries
with a full hardware FIFO even with pipelines disabled. See the
[simulator recheck](#rp2-serial-recheck) below.

Both `tools/test_serial_flush.sh` cases and the pipeline-free raw
serial transfer passed with interrupts enabled and masked. With
`PROCESS_CONF_PIPELINES=0`, the ATmega328P flush test retained
byte-identical flash contents, 1,176 flash bytes and 158 static RAM
bytes. The four ATmega2560 UART templates compiled, and all 69
scheduler lifecycle and 33 AVR system checks passed.

### RP2 serial recheck

On 13 December 2026 Protosim **08h** corrected the simulated TX
interrupt and the RP2040 wake time under `--warp`. The same order 13
firmware ran on Linux and on Windows under Wine 11.23. Both hosts
delivered all 80 bytes, including embedded NUL, with unchanged final
byte times of 88.108 ms on RP2040 and 88.059 ms on RP2350.

| Target | UART0 entries | First scheduler turn µs | Awake ms in 150 ms |
|---|---:|---:|---:|
| RP2040 | 91,731 → 8 | 33,339 → 68 | 54.782 → 4.913 |
| RP2350 | 124,817 → 8 | 33,339 → 52 | 54.729 → 4.828 |

These are simulator measurements. Flash and static RAM stayed at
10,600 and 2,052 bytes on RP2040 and 9,908 and 1,688 bytes on RP2350.
The raw serial control with pipelines disabled also took eight
interrupts per chip. All 18 cases in
`bash tools/test_serial_tx.sh avr rp2` passed on Linux.

## 13a Remote shell replies

The RP2040 integration test exposed a second TX problem. In
[`60-two-cores`](../examples/8-multicore/60-two-cores/60-two-cores.ino),
`write upper hello` could produce `Hok` followed by `> ELLO`. Both
the original build and the order 13 refill reproduced this over a
pseudo-terminal at 1:1, 1:3 and 2:7. The shell woke `upper` on core 1
before queuing its own reply on core 0. Both writers use the same
TX pipe, so each byte was valid but neither message was intact.

The [shell](../src/mod/shell.h) now uses
[paired writes](ipc.md#publishing-to-two-pipes-together) for a remote
command. It publishes the eight-byte reply and prompt first and the
input second, then releases the shared lock before either wakeup. If
either write cannot fit, it queues neither and the shell reports
`?`. No extra buffer or process field is needed. The single-core
shell still takes the ordinary write path.

On RP2040 the complete interactive sequence passed at 1:1, 1:3, 3:1,
7:2, 2:7, 13:1 and 1:13. The serial TX suite adds six exact replays
across RP2040 and RP2350 at 1:1, 1:3 and 3:1. It rejects eight input
bytes for a seven-byte pipe and verifies that `héllo` produces
`HéLLO` after the prompt. The host checks cover wrap on both pipes,
full destinations, rejected aliases and visibility at callback time.

For timing, replay `join upper serial:0\rwrite upper hello\r` with
`--warp --core-skew 3:1 --run-ms 85`. All three builds delivered the
same 59 bytes at this ratio. The columns compare order 12, the TX
refill alone and the paired reply.

| Target | Flash B | Static RAM B | Simulated awake ms |
|---|---:|---:|---:|
| RP2040 | 17936 → 18352 → 18844 | 2828 | 1.733 → 1.663 → 1.667 |
| RP2350 | 16444 → 16820 → 17296 | 2464 | 1.338 → 1.363 → 1.367 |

### Orders 13 and 13a regression checks

The final Linux rerun passed all 18 serial TX checks, both raw flush
checks, 69 lifecycle checks, 14 UTF-8 checks, 39 RP2 checks and 33
AVR system checks. The RP2 suite includes the interactive shell with
three core ratios. Both host lifecycle builds also passed at `-O3`
with LTO and undefined-behavior traps. Physical timing and simultaneous
core execution still need order 10.

## 12 Process startup and mailbox reuse

On 13 December 2026 the [startup probe](../tools/tests/process_turns.ino)
registered five processes with a full shared ring and polled one before
dispatch. On ATmega328P, RP2040 and RP2350 the previous scheduler made
16 calls before INIT and delivered zero INITs. Each target now delivers
five INITs, zero early calls and the pending poll. Registration uses
[the existing priority pass](scheduler.md#64-process_new), preserving the
argument pointer in the space used later by the continuation. A process
destroyed before that pass goes directly to cleanup.

The [basic shell](../examples/3-processes/20-process-basic/20-process-basic.ino)
previously produced no output on ATmega328P. Its zero-initialized instance
lacked a thread. Using the descriptor exposed a seven-NUL prefix from
reading a flash string through the RAM pipe API. One shared prompt now
gives the same 37 bytes for `hello` on all three targets.

### Startup and steady-state costs

Linux Protosim with order 08c, avr-gcc 15.3, Arm GNU 14.2 and Pico SDK
2.2.0 ran both snapshots. The startup columns use 64 batches of three
successful registrations with empty queues, timed through idle. The
maximum first turn measures just the first `process_run()` of each batch.
Starting several processes in one pass shortens total startup and can
lengthen that first turn. Keep INIT handlers short and yield long work.
All times are simulated µs. Flash and static RAM are whole-sketch bytes.

| Target | 64 batches | Max first turn | Startup flash | Static RAM |
|---|---:|---:|---:|---:|
| ATmega328P | 7176 → 5712 | 16 → 32 | 2704 → 2808 | 247 |
| RP2040 | 920 → 749 | 2 → 4 | 9944 → 9880 | 1796 |
| RP2350 | 497 → 368 | 1 → 3 | 9292 → 9236 | 1432 |

The existing 512-turn test still delivers an event on turn one under
continuous polling and completes cleanup in two turns. Inboxes are off.
The default ring has four entries. The three-entry case uses the same
sketch with `-DPROCESS_CONF_EVENT_QUEUE_SIZE=3`.

| Target | Idle | Poll | Directed event | Flash | Static RAM |
|---|---:|---:|---:|---:|---:|
| ATmega328P | 1640 → 1640 | 6648 → 6812 | 7772 → 8156 | 2852 → 2866 | 186 |
| ATmega328P, three entries | 1636 → 1640 | 6652 → 6812 | 21536 → 8316 | 2942 → 2876 | 181 |
| RP2040 | 168 → 168 | 787 → 811 | 999 → 1028 | 10180 → 10116 | 1696 |
| RP2350 | 116 → 116 | 518 → 526 | 655 → 683 | 9552 → 9496 | 1332 |

The check for a child started during a poll adds work to directed
dispatch. Increment and compare replaces division on non-power-of-two
rings, including the three-entry default on small AVRs. ATtiny25
`52-sentinel` went from 35.635 to 32.197 ms awake in 647 simulated
seconds. Its sleep percentage rounds to 100.00. The systems check now
requires a positive awake time no greater than one part in 10,000.
ATtiny45 `51-keeper` occupies 4086 flash bytes and 168 RAM bytes, leaving
only 10 flash bytes. ATtiny85 `50-port` ends at `0x1402`, 254 bytes below
slot zero, with static RAM unchanged at 298 bytes.

An out-of-range ring could prevent cleanup from returning. With 257
slots, one send and receive followed by 255 sends wrapped the head to
zero. The backward scan narrowed 256 to zero at every step. A host
reproduction timed out during unlink. The compiler now rejects active
ring sizes outside 1–256, with no extra work at runtime. A 256-slot
ring released the process and returned to idle. A one-slot ring rejected
the post and delivered INIT, a pending poll and cleanup with either
inbox setting.

### Remote delivery and release

Before the change, the [mailbox test](../tools/tests/process_mail.ino)
lost a destroy request, missed a poll after 256 overflows and delivered
old operations to a replacement on RP2040 with inboxes both off and on.
The [new protocol](rp2.md#both-cores) bounds the sender's work to one
attempt. The owner cancels queued operations before releasing storage.
The [host interleaving](../tools/tests/process_publish.c) holds a sender
at publication for three scheduler turns and checks for one cleanup.
The [AVR slot fixture](../tools/tests/process_slot.ino) uses the boot page
service to remove a module with queued work and starts it again in the
same RAM. Both inbox modes pass.

Removing the two unused self-mailboxes saves 384 static bytes on RP2040
with the default depth. Keeping the two enqueue paths out of line avoids
duplicate code under `-O3`. The two-core `61-cross-core` sketch went from
16344 to 15856 flash bytes and 2928 to 2544 static RAM bytes. All three
3,000-value streams retained their counts and sums. With
`--warp --exit-on-uart PASS`, elapsed simulated ms changed from 69.129
to 65.642 at 1:1, 207.096 to 198.246 at 13:1 and 3210.920 to 3213.717 at
1:13. Board timing and simultaneous execution still need order 10.

### RP2350 pool stress test

The RP2350 build of `61-cross-core` went from 15,188 to 14,772 flash
bytes and 2,564 to 2,180 static RAM bytes. The RP2 suite builds this
experimental target. Running it separately at 1:1 exposed incorrect
mutual exclusion in Protosim 08c. All three counts reached 3,000,
but the message sum was 737,953,746 instead of 4,501,500. All eight
other ratios passed. Elapsed simulated ms changed from 3,204.249 to
3,206.246 at 1:13 and 3,204.648 to 3,206.644 at 1:64.

The [byte lock probe](../tools/tests/rp2350_byte_lock.ino) isolates
the same problem without a scheduler. The second core claims a shared
byte, then the first core succeeds with a stale reservation. Linux and
Windows under isolated Wine agreed at 1:1, 13:1 and 1:13. A temporary
Linux simulator that rejected stale stores gave the expected counts
and sums at all nine ratios with the unchanged firmware. Protosim
**08f** records the commands and acceptance checks. Keep the SDK lock
in place.

With Protosim `1ae51bb`, Linux and Windows under Wine both returned
4,501,500 for the message sum and recovered all four pool blocks at
eight ratios including 1:1. The 1:64 control passed with 128 values.
The full 1:64 rerun ended before a result on both hosts.

### Order 12 checks

Run the [reproduction gates](#reproduction-gates), especially
`bash tools/test_process_lifecycle.sh avr rp2`. Its 69 checks include
20 mailbox cases with both inbox modes, five interleavings and depths
16 on RP2040 and 9 on RP2350. Host builds with GCC 16.2, `-O3 -flto`
and undefined-behavior traps passed ring sizes 4, 7, 9, 16, 255 and 256
with both inbox modes. The 512 AVR interrupt phases passed on both
ATmegas. The storage, UTF-8, shared ADC, systems and loader stack suites
passed 6, 14, 15, 33 and 3 checks respectively. Two runs of identical
loader code and data touched 75–77 bytes on ATtiny85, 94 on ATmega328P
and 103–106 on ATmega2560. The deepest observed writes matched order 07.
The RP2 suite passed 37 checks, including all nine RP2040 stress
ratios. The 20 RP2 mailbox captures, both startup probes and both
64-byte shell `ps` replies matched byte for byte on Linux and the
Windows build under isolated Wine 11.23.

## 09 Optional screen diffs

On 12 December 2026 the [40×12 demo](../examples/7-text-ui/22-tui-render/22-tui-render.ino)
repainted 53 bytes for a status change and 65 for an in-place edit.
The [optional renderer](tui.md#76-optional-screen-diffs) compares the
final UTF-8 bytes and style of each cell, using one saved screen and
one scratch row. The same edits now take 12 and 17 bytes. Select
`-DTUI_RENDER_MODE=TUI_RENDER_BUFFERED` across the build. Damage
tracking stays the default.

### Display and storage

These order 09 measurements predate [idle row reuse](#tui-04-idle-frames).
Set `-DTUI_SCREEN_REUSE=0` for the original buffered configuration.

With avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0, all eleven frames
matched the full redraw in characters and attributes on each target.
The eight original Linux captures and the three [RP2350 captures](#rp2350-terminal-rendering)
matched the Windows executable under an isolated Wine 11.23 prefix
byte for byte. The original damage captures were unchanged. The Uno
kept its original flash and RAM sizes and ran all 19 checks in
`25-tui-robust`. The table shows whole-sketch sizes in bytes.

| Target | Damage flash | Buffered flash | Damage static RAM | Buffered static RAM |
|---|---:|---:|---:|---:|
| ATmega328P | 12,430 | — | 1,443 | — |
| ATmega2560 | 12,686 | 12,226 | 4,161 | 6,606 |
| RP2040 | 23,692 | 23,200 | 5,896 | 7,996 |
| RP2350 | 21,988 | 21,668 | 5,540 | 7,640 |

A new 120-column test first failed when a jump to column 101 went to
column 11. The shared [mcurses formatter](../src/lib/text/mcurses.c)
now retains the middle zero. The test checks every row and column
number from 1 to 255. This fix left both AVR image sizes unchanged
and added 8 flash bytes to the default RP2040 demo. Enabling the
optional renderer is the only change in the table's buffered builds.

The 520 six-byte cells replace the render queue. Net static RAM rose
by 2,445 bytes on the Mega and 2,100 on each RP2 chip. On all three the
full redraw sent 21,661 bytes, damage tracking sent 2,897 and the
buffered version sent 1,653, including 39 bytes of test markers.
That saves 43% over damage tracking. The initial paint fell from
1,943 to 788 bytes. The unchanged frame stayed at zero and appending
a log line stayed at 19. AVR used 9,600 baud and both RP2 chips used 115,200.

### Time per frame and per call

The [timing sketch](../tools/tests/tui_bench.ino) draws a double border,
a flash label and a counter, then changes one digit. Each entry gives
total simulated µs for the frame and the longest call in µs. A buffered
call handles at most one row. The timer includes the counting sink and
timing overhead. Layout and UART transmission are outside the interval.

| Target | Renderer | First | Unchanged | Digit |
|---|---|---:|---:|---:|
| ATmega2560 | Damage | 24,516 / 24,516 | 16 / 16 | 24,472 / 24,472 |
| ATmega2560 | Buffered | 15,420 / 2,632 | 4,496 / 580 | 4,956 / 932 |
| RP2040 | Damage | 2,192 / 2,192 | 2 / 2 | 2,188 / 2,188 |
| RP2040 | Buffered | 1,686 / 274 | 501 / 62 | 543 / 92 |
| RP2350 | Damage | 1,343 / 1,343 | <1 / <1 | 1,340 / 1,340 |
| RP2350 | Buffered | 839 / 158 | 173 / 26 | 203 / 49 |

Linux and Windows under Wine reported identical times and byte counts
for both modes on both RP2 chips. The RP2350 timer did not advance
during the unchanged damage pass.
The digit change sent 7 bytes in place of 1,046. With reuse disabled,
the renderer rebuilds every row. Use damage tracking for mostly
static displays. For cooperative updates yield between steps and
resume after TX space becomes available. A synchronous drain adds
its own latency. The timings are simulator observations only.

### Order 09 checks

Run from the repository root with Protosim in the sibling checkout,
the cross-compilers in PATH and `PICO_SDK_PATH` set.

```sh
SANITIZE=1 bash tools/test_tui.sh host
bash tools/test_tui.sh avr rp2
```

The [host suite](../tools/tests/tui_screen.c) passed with address and
undefined-behavior sanitizers at four and eight bytes per cell payload.
It checks partial UTF-8, wide glyphs, combining marks, clipping,
overlap, attributes and invalidation. It exercises every offset of
a four-byte ring with a synchronous drain and a 37-byte asynchronous
ring with one byte too little for a 22-byte style and a four-byte
glyph. On retry the complete styled glyph arrived exactly once.
The terminal comparison uses the demo's single-column
glyphs. The host checks independently compare exact wide-text output.

### RP2350 terminal rendering

On 13 December 2026 both renderers stopped after 25 initialization
bytes with the earlier Protosim build. The first sibling walk was
correct. The M33 decoder jumped to zero on a signed halfword multiply
after the walk, then on a wide `REV16` once multiplication worked.
A logical right shift in `strlen` was decoded as arithmetic, adding
two NUL bytes after a one-character line in frames E and F.

Use a Protosim build that passes the **08d–08e** probes
`halfword_multiply.elf` and `layout_ops.elf`. No firmware changes
were needed. `bash tools/test_tui.sh rp2` now runs both chips,
compares each renderer with its full redraw and compares the complete
UART streams across chips. Linux and the Windows build under isolated
Wine 11.23 agreed on all six images, including the final marker.
At the default 9,600 baud the RP2350 damage demo also sent 2,897 bytes
and `25-tui-robust` passed all 19 checks on both hosts.

The Linux rerun passed all 39 checks in `tools/test_rp2.sh`. With
`rp2` selected, the lifecycle, serial TX, UTF-8 and regex benchmark
suites passed 62, 12, 10 and 8 checks respectively. Both chips still
delivered the directed event on the first scheduler turn with a slow
UART. All 16 UTF-8 and regex firmware captures matched the earlier
Linux build on both hosts. The AVR display sizes and times were
unchanged. The host screen checks passed with both sanitizers.

### TUI 04 Idle frames

On 13 December 2026 the [40×12 benchmark](../tools/tests/tui_bench.ino)
at `b1d387f` rebuilt all twelve rows to send zero bytes on an idle
frame. The [buffered renderer](../src/lib/tui/tui_screen.c) now uses
the scratch row between frames to store the exact paint order, bounds,
visibility, styles and borders. When those match, each step compares
the current text and scroll bytes with the saved cells for one row.
The comparison uses no hashes and saves no text pointers. Overlapping
layers, unsupported spans and changed rows use the normal compositor.
If the records exceed the scratch row, the full frame takes that path.

The table gives simulated µs for the frame and the longest step.
The timer excludes layout and serial transmission. Disabling reuse
reproduced the [original measurements](#time-per-frame-and-per-call).
Linux and Windows under isolated Wine 11.23 gave identical times and
byte counts for all six benchmark images.

| Target | Idle before | Idle with reuse | First paint with reuse | Digit with reuse |
|---|---:|---:|---:|---:|
| ATmega2560 | 4,496 / 580 | 504 / 80 | 15,284 / 2,620 | 1,432 / 952 |
| RP2040 | 501 / 62 | 59 / 9 | 1,693 / 277 | 154 / 97 |
| RP2350 | 173 / 26 | 38 / 6 | 840 / 159 | 89 / 53 |

Both settings sent 770 bytes on first paint, zero while idle and
seven for the digit. Total time for a changed digit fell on every
target. The longest call during that edit grew by 20, 5 and 4 µs
respectively because a late mismatch can require both comparison and
composition. Calls still handle at most one row.

Whole-sketch sizes for [example 22](../examples/7-text-ui/22-tui-render/22-tui-render.ino)
use avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0. Reuse defaults on
for buffered rendering. Set `-DTUI_SCREEN_REUSE=0` across the build
for the smaller image. The default damage renderer and Uno sizes
did not change.

| Target | Flash off → on, B | Static RAM off → on, B |
|---|---:|---:|
| ATmega2560 | 12,226 → 13,038 | 6,606 → 6,607 |
| RP2040 | 23,200 → 24,624 | 7,996 → 7,996 |
| RP2350 | 21,668 → 23,036 | 7,640 → 7,640 |

With `-fstack-usage`, AVR LTO reported 44 → 46 bytes for `render`.
Arm GCC reported 120 → 120 bytes on RP2040 and 104 → 112 on RP2350
for `tui_screen_step`. The layout helper uses 18 bytes on AVR and
48 on Arm. These are individual compiler estimates. Total stack
usage also depends on the active call chain and interrupts.

Repeat the [order 09 checks](#order-09-checks) with Protosim `711aa68`.
The runner compares first, idle and digit output sizes with reuse off
and on, and requires lower idle time and a shorter longest idle step.
All eleven demo frames matched the full redraw on the Mega and both
RP2 chips. Both buffered configurations on both hosts reproduced the
original 1,653-byte stream exactly. The Uno passed all 19 robustness
checks.

The [host tests](../tools/tests/tui_screen.c) covered moved, hidden
and removed elements, in-place UTF-8 edits, scroll attributes, changed
borders, a layout too large to cache and a TX stall at column zero.
Both reuse settings passed address and undefined-behavior checks with
four- and eight-byte glyph slots. A separate comparison of 38,400
frames per slot size at four, five and eight bytes found identical
UART output and saved cells with reuse off and on.

## Generated DFA and interrupt polls

Order 08 on 12 December 2026 used avr-gcc 15.3, Arm GNU 14.2, Pico SDK
2.2.0 and Protosim. Before this order `tools/regexc --dfa` returned
usage and status 2. The [generator](../tools/regex_dfa.c) now emits
bounded tables for fixed, case-sensitive, whole-record matches.
Thompson remains the default. See the [build choices](regex.md#fixed-records-with-a-generated-dfa)
and [serial filter](../examples/4-modules/34-regex/34-regex.ino).

### Matcher measurements

The [benchmark](../tools/tests/regex_bench.ino) uses `^T=-?[0-9]+°C$`,
an 11-state limit, no runtime parser and no search. The sparse table
uses `--max-bytes 113`. Both direct rows use the same 242-byte table.
Only direct-only builds remove the interval search with
`REGEX_CONF_DFA_SPARSE=0`. Every stream includes the program view,
decoder, progress fields and any workspace. Flash and static RAM count
the entire instrumented sketch. The stack sample shows the deepest
changed byte after marking 512 bytes below SP, including interrupts.
Untouched stack space can escape this measurement.

The timed loop calls `regex_match` 128 times on `T=-42°C`, excluding
program loading. Cycles per record are estimates from simulated µs
times 16, 125 or 150 MHz divided by 128. AVR timer resolution was 4 µs
and RP resolution was 1 µs. RP2350 is experimental. No board was used.

| Target | Matcher | Table B | Stream B | Flash B | Static RAM B | Stack B | µs/128 | Cycles/record | Max turn µs | Turns/64 |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| ATmega328P | Thompson | 69 | 65 | 6662 | 345 | 134 | 68708 | 8589 | 608 | 128 |
| ATmega328P | sparse | 113 | 27 | 6004 | 307 | 129 | 52484 | 6561 | 460 | 128 |
| ATmega328P | direct | 242 | 27 | 6134 | 307 | 127 | 21776 | 2722 | 440 | 64 |
| ATmega328P | direct-only | 242 | 22 | 5742 | 302 | 105 | 18696 | 2337 | 396 | 64 |
| ATmega2560 | Thompson | 69 | 69 | 7476 | 349 | 150 | 73024 | 9128 | 644 | 128 |
| ATmega2560 | sparse | 113 | 31 | 6760 | 311 | 150 | 54576 | 6822 | 476 | 128 |
| ATmega2560 | direct | 242 | 31 | 6890 | 311 | 147 | 23300 | 2913 | 464 | 64 |
| ATmega2560 | direct-only | 242 | 26 | 6332 | 306 | 118 | 19716 | 2465 | 416 | 64 |
| RP2040 | Thompson | 69 | 78 | 13688 | 1816 | 356 | 4108 | 4012 | 42 | 128 |
| RP2040 | sparse | 113 | 32 | 13844 | 1768 | 328 | 2446 | 2389 | 33 | 128 |
| RP2040 | direct | 242 | 32 | 13972 | 1768 | 328 | 820 | 801 | 32 | 64 |
| RP2040 | direct-only | 242 | 28 | 13228 | 1764 | 328 | 764 | 746 | 29 | 64 |
| RP2350 | Thompson | 69 | 78 | 12772 | 1452 | 324 | 2979 | 3491 | 30 | 128 |
| RP2350 | sparse | 113 | 32 | 13144 | 1404 | 276 | 1882 | 2205 | 24 | 128 |
| RP2350 | direct | 242 | 32 | 13272 | 1404 | 284 | 612 | 717 | 23 | 64 |
| RP2350 | direct-only | 242 | 28 | 12440 | 1400 | 284 | 514 | 602 | 20 | 64 |

The pipe test repeats four LF-terminated records 16 times. They are
`T=-42°C`, `T=123456789°C`, `T=bad` and `X😀` followed by byte `ff`.
It checks `110!` each time, including malformed input after an early
miss. The last two columns give the longest observed `process_run()`
and the total turns for all 64 records. One turn can deliver a poll
and one event to this filter. At 16 units per dispatch that bounds
the filter to 32 units per turn in this setup. A DFA scalar costs
one unit per UTF-8 byte, one transition and at most
`ceil(log2(boundaries + 1))` comparisons. EOF costs one more unit.
The byte scan, IPC operations and interrupt latency affect elapsed
time. These samples do not establish a hardware worst case.

Direct-only matching was 3.68× and 3.70× as fast as Thompson on the
two AVRs and 5.38× and 5.80× on RP2040 and RP2350. Each stream saved
43 bytes on AVR or 50 on RP. This pattern needs 173 additional flash
bytes per direct table. With one pattern the smaller executor more
than paid for it. Retaining sparse support increased whole-sketch flash
on RP. For several large tables measure the combined link before
switching. The host checks also reject a seven-state or 112-byte cap,
a pattern exceeding 255 states, unsupported syntax and damaged tables.

### A lost interrupt poll

With the original scheduler, example 34 on ATmega328P and ATmega2560
returned only 1,931 and 2,619 replies for 3,000 records using the
direct-only DFA at 16 units. Allowing 4.5 simulated seconds made no
difference. At 512 units even Thompson lost seven replies on ATmega328P.
At 115,200 baud, 8N1, about 184 bytes can arrive during a 16 ms tick.
The default 64-byte RX ring holds 63.

The [interrupt probe](../tools/tests/process_poll_irq.ino) fires one
Timer1 interrupt at each delay from 1 to 512 cycles around a directed
event. There is no tick or second wake. Each AVR missed 20 polls.
An ISR could set `needs_poll` between the load and store of the packed
state byte on entry to or return from a callback. Guarding only the
return still lost eight polls. [Dispatch](../src/sys/process.c) now
saves and restores AVR interrupt state around each update. The callback
itself stays interruptible. Both chips passed all 512 delays.

On RP2 `needs_poll` now has its own byte in existing padding before
the thread pointer. In the disassembly of both probes, `process_poll`
reads the state at offset 13 and writes the flag with `strb` at
offset 14. Rebuild all RP2 objects together because the flag
layout changed. Protecting both writes with interrupt guards instead
took 877 and 638 µs per 512 poll turns on RP2040 and RP2350. The
[turn probe](../tools/tests/process_turns.ino) checks the new offsets.
Times below are µs per 512 turns before and after the scheduler fix.
Static RAM stayed constant, cleanup took two turns and the pending
event ran on turn one under continuous polling.

| Target | Idle | Poll | Directed event | Flash B | Static RAM B |
|---|---:|---:|---:|---:|---:|
| ATmega328P | 1640 → 1640 | 6360 → 6648 | 7488 → 7772 | 2838 → 2852 | 186 |
| ATmega2560 | 1704 → 1704 | 6620 → 6908 | 7676 → 7968 | 2994 → 3008 | 186 |
| RP2040 | 168 → 168 | 791 → 787 | 995 → 999 | 10196 → 10180 | 1696 |
| RP2350 | 116 → 116 | 526 → 519 | 655 → 655 | 9536 → 9552 | 1332 |

### Order 08 checks

The [differential suite](../tools/tests/regex_dfa.c) compared terminal
status and released bytes across 31 programs, 7,254 records and 48,682
splits at one unit per call. This includes a 255-state machine and a
510-boundary class. An extra local run with 1,024 seeded expressions
and GCC undefined-behavior traps agreed on 1,749,546 splits in total.
An independent comparison with Python `re.fullmatch` passed
45,000 cases using the [reference generator](../tools/tests/regex_reference.py)
and another 55,123 checks around scalar boundaries, byte caps and NUL.
Both original version 1 headers regenerated byte for byte. The separate
Python backreference comparison passed all 9,600 cases. The RE2
comparison passed 90,000 cases each for Thompson and backtracking.

The [regex suite](../tools/test_regex.sh) passed 49 checks. Both AVRs
and two-core RP2040 produced exactly `101` 1,000 times at 115,200 baud
on Thompson at 512 units and direct-only DFA at 16 units. The suite
also checks far flash at `0x11000` on ATmega2560, forwarding, full
outputs and private inboxes. The RP2350 serial pipe filter was build-only.
Linux and Windows Protosim under isolated Wine 11.23 produced identical
UART bytes for all 16 benchmark ELFs, the scheduler probes, the failing
AVR interrupt and serial reproductions and all six corrected serial
runs across the two AVRs and RP2040. With `AVR_RELAX=1` the AVR suites
passed all nine lifecycle and 41 regex checks as well.

The standalone build exposed a separate dependency. Disabling process
pipelines still compiled the serial adapter and failed on the missing
`process_ipc_wake` and `PROCESS_SET_PIPEIN` on both AVRs and RP2040.
The [adapter](../src/sys/process/serial_private.h) and its declarations
now follow `PROCESS_CONF_PIPELINES`. The low-level UART still works.
With pipelines, streaming and sparse maps off, example 27 using the
direct table produced the same `PASS regex` on both hosts. There were
no linked scheduler, serial process, regex compiler or feed/finish
symbols. Rebuilding the 16 benchmark binaries with the adapter guard
left every firmware byte unchanged.

| Standalone DFA | Flash B | Static RAM B |
|---|---:|---:|
| ATmega328P | 2160 | 96 |
| ATmega2560 | 2758 | 104 |
| RP2040 | 8892 | 1560 |
| RP2350 | 8056 | 1196 |

The rerun passed 23 lifecycle and pipe checks, 15 ADC checks, both
serial flush modes, six process storage checks, 14 UTF-8 checks, 11
memory checks and 33 systems checks. `50-port` on ATtiny85 now uses
5,086 flash and 298 static RAM bytes. Its end at `0x13de` still fits
below slot 0 at `0x1500`. The loader probes touched 77, 94 and 106
stack bytes on ATtiny85, ATmega328P and ATmega2560.

All 37 RP2 gates passed across two stages. One incremental build of
`33-your-own-module` had linked the new sketch to an older scheduler
object after an export preserved source timestamps. Its `process_poll`
still wrote offset 13 and the UART stayed silent. Recompiling the
library restored all 42 bytes. The relinked firmware matched a fresh
build byte for byte. The fresh transcript stage passed all 15 examples
and the timer comparison. The other 21 checks passed with rebuilt
objects, including both shells and nine cross-core schedules.

## Heap gap and module budgets

Order 07 on 12 December 2026 used avr-gcc 15.3, Arm GNU 14.2 and Pico SDK
2.2.0. The AVR sketch builder omitted `sys/mem.c`. The RP2040 link failed
on the AVR symbol `__brkval`. The old `int` could also turn a 36,864-byte
gap into a negative number on AVR.

Include [`<sys/mem.h>`](../src/sys/mem.h), rebuild callers and use
`int32_t gap = free_mem();`. Check for `FREE_MEM_UNAVAILABLE` (−1) first.
Zero means the heap has reached its limit. Positive results count bytes
above the current break. They exclude holes from freed allocations and
make no allowance for allocator overhead, interrupts or future calls.

- AVR uses the configured avr-libc heap end or the stack pointer when
  the end is unset. Only the stack pointer read masks interrupts. Weak
  references keep allocator state out of a sketch that never allocates.
- Pico SDK newlib uses `_sbrk(0)` and the main RAM limit. Both stacks
  live elsewhere. Sample in foreground code while allocation is idle on
  both cores. The SDK can write back its break even for a zero increment.
  An out-of-range break, other RP2 libc builds and host builds return −1.

The [probe](../tools/tests/memory.ino) sums 512 samples with interrupts
enabled. Times are simulated microseconds including loop overhead. The
AVR baseline adds the missing source and includes `cc.h` before the old
header. Both versions use the corrected size accounting. Neither AVR
baseline calls `malloc`. The 4 µs change on the 16 MHz ATmega328P is just
one timer tick. RP2 had no working baseline.

| Target | Gap B | µs per 512, before → after | Flash B | Static RAM B |
|---|---:|---:|---:|---:|
| ATmega328P | 1982 | 1608 → 1604 | 1248 → 1328 | 59 → 55 |
| ATmega2560 | 8124 | 1704 → 1668 | 1394 → 1472 | 59 → 55 |
| RP2040 | 260620 | 192 | 8080 | 1524 |
| RP2350 | 523128 | 150 | 7308 | 1160 |

With the allocator linked, the AVR probes took 2,188 and 2,248 µs and
occupied 2,048 and 2,192 flash bytes respectively, both with 65 static
RAM bytes. They check a real allocation, a synthetic 36,864-byte gap,
an exhausted range and preservation of both interrupt states. The RP2
probes check a 32-byte break change, exhaustion and invalid breaks.

The dashboard previously printed 65,535 on RP2040, lost the AVR labels
when the TX ring filled and cleared the borrowed command before dispatch.
The [example](../examples/7-text-ui/21-process-mcurses/21-process-mcurses.ino)
now yields between writes and holds each command in place until consumed.
With `sram`, `clear` and `help` arriving during startup, both displays
produced all 240 separator characters. The status field and command
reply agreed at 1,453 B on ATmega328P and 259,924 B on RP2040.
Using elapsed microseconds avoided pulling 896 bytes of division code
into RP2350 RAM when the sketch switched from loop counts to clock time.

| Dashboard | Flash B, before → after | Static RAM B, before → after |
|---|---:|---:|
| ATmega328P | 9854 → 10450 | 586 → 570 |
| RP2040 | 19492 → 19388 | 2204 → 2220 |
| RP2350 | 18200 → 18080 | 1840 → 1856 |

Linux and Windows Protosim under an isolated Wine 11.23 prefix emitted
identical UART bytes for the eight memory images and the two dashboard
transcripts. Both hosts received just 32 startup bytes from the RP2350
dashboard, also seen on Linux before this change. The RP2350 heap
probe used polled UART. The [08b rerun](#protosim-08b-rerun) confirmed
that the dashboard still stalls after SDK startup. All times are
simulator estimates.

The RP2 checks used tracked sources plus the campaign changes. A separate
build of the full checkout exposed dependencies on the former `vterm.h`
and `ipc_pool_t` in the ncurses prototype. Its [original files](../extras/ncurses/README.md)
now live outside the source tree compiled by Arduino and the Pico SDK.

**Loader.** A 41-byte process previously passed the host build for a
40-byte slot. Both the module builder and the ATtiny port now check the
linked descriptor before replacing a file or writing any pages. The
[loader test](../tools/test_loader_memory.sh) accepts exact fits and
rejects one byte over the limit. The earlier ELF survived each rejection.
The target-side checks remain in force. `upper` uses 37 B, `blink` 33 B
and `vcc` 31 B of slot RAM.

| Kernel | Flash B | Static RAM B including slots | Slot B each | Stack area B | Deepest observed write B | Untouched B |
|---|---:|---:|---:|---:|---:|---:|
| ATtiny85 `50-port` | 5076 | 298 | 40 | 214 | 77 | 137 |
| ATmega328P `42-shell-loader` | 8458 | 1066 | 48 | 982 | 94 | 888 |
| ATmega2560 `42-shell-loader` | 8650 | 1212 | 48 | 6980 | 106 | 6874 |

Flash is for the regular kernels. A test-only constructor filled unused
SRAM with `0xa5` before `main` in heap-free builds with the same static RAM.
Protosim dumped the range at `process_new` through the second module start.
The table gives the deepest write seen across three runs. Interrupt timing
varies. Unwritten local storage, matching bytes and later calls can escape
this measurement. Keep a margin and repeat on the actual board.

### Reading the size tables

Orders before 07 retain the old tool output for comparison within each
experiment. Use the [new size report](../tools/lib/sketch_size.sh) for
budgets. It counts loaded bytes in flash and static storage at its run
address. AVR initialized data can count in both, even if marked read-only.
EEPROM and fuses count in neither. The old report charged three extra bytes
to both totals for `50-port` and missed 122 RAM bytes in the original AVR
dashboard. RP2 totals include alignment up to the heap and data in the
scratch banks. They exclude heap and stack reservations. The previous
RP2040 dashboard report was 23,588 B flash and 3,948 B RAM for the
19,492 B and 2,204 B baseline above.

The three benchmarks below reproduced their original timings. The pairs
give current flash and static RAM in bytes, respectively.

| Current fixture | ATmega328P | RP2040 | RP2350 |
|---|---:|---:|---:|
| Native UTF-8 benchmark | 1680 / 198 | 8624 / 1648 | 8072 / 1284 |
| Scheduler, inbox off | 2838 / 186 | 10196 / 1696 | 9536 / 1332 |
| Pipe | 1684 / 92 | 8580 / 1568 | 7800 / 1204 |

With the same accounting, `40-shell` uses 7,268 / 613 on ATmega328P,
15,336 / 2,340 on RP2040 and 14,172 / 1,976 on RP2350. The size tests
cross-check AVR section names and Pico SDK linker symbols. They include
seven EEPROM bytes, three fuse bytes and five `.noinit` bytes on AVR,
and data loaded into both scratch banks on RP2.

The order 07 rerun passed all 11 memory and dashboard checks, 6 process
storage checks, 21 scheduler and pipe checks, 14 UTF-8 checks, 33 systems
checks and 37 RP2 suite checks. The RP2 suite includes all 15 matching
AVR and RP2040 example transcripts and nine cross-core interleavings.
The standalone memory source also compiled with warnings treated as
errors on ATtiny25/45/85 and ATmega328P/2560.

## UTF-8 measurements

The [benchmark](../tools/tests/utf8_bench.ino) repeats each operation 128
times on a 64-byte RAM span. The mixed sample repeats `abé水😀12345`
four times. Results are microseconds reported by the simulated core.
The baseline, current portable build and current native build use the
same sketch. Flash and static RAM are totals for that linked sketch.
They exclude the stack. A sketch that never calls the scans can discard
them at link time.

| Target and mode | ASCII count | ASCII valid | Mixed count | Mixed valid | Flash B | RAM B |
|---|---:|---:|---:|---:|---:|---:|
| ATmega328P baseline | 8920 | 7868 | 7284 | 10148 | 1580 | 198 |
| ATmega328P portable | 6436 | 6360 | 6284 | 8992 | 1658 | 198 |
| ATmega328P native | 3816 | 4292 | 5776 | 8300 | 1680 | 198 |
| RP2040 baseline | 817 | 827 | 781 | 1118 | 12696 | 3264 |
| RP2040 portable | 693 | 686 | 771 | 907 | 12664 | 3264 |
| RP2040 native | 430 | 214 | 615 | 898 | 12720 | 3264 |
| RP2350 baseline | 615 | 572 | 611 | 862 | 11896 | 2876 |
| RP2350 portable | 570 | 676 | 682 | 795 | 12096 | 2876 |
| RP2350 native | 350 | 229 | 528 | 803 | 12168 | 2876 |

Measured with avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0 using
Protosim with the Thumb return correction. Windows under Wine and Linux
gave identical native transcripts. The RP2350 is experimental. Its mixed
validation was slightly faster in the portable build. Choose flags using
the project's own text mix. [Unicode](unicode.md) describes the switches.

In order 02 the normal AVR build of `50-port` ended at `0x152a`.
Sharing function prologues moved `__data_load_end` to `0x14f8` with
298 bytes of static RAM. The first slot starts at `0x1500`. The same
flag increased the size of all three ATtiny25 examples by 70–78 bytes,
so only the ATtiny85 port enables it by default. See [loader](loader.md).

## AVR linker relaxation

Set `AVR_RELAX=1` when invoking `tools/build_sketch.sh` to let the AVR
linker replace calls and jumps with shorter relative instructions when
the destination is in range. The default stays off because changing the
instruction sequence affects timing and module addresses. Rebuild any
loadable modules against the resulting kernel.

| Sketch | ATmega328P flash B, default → relaxed | ATmega2560 flash B, default → relaxed |
|---|---:|---:|
| `40-shell` | 7176 → 7028 | 7372 → 7180 |
| `42-shell-loader` | 8408 → 8250 | 8600 → 8362 |
| `22-tui-render` | 12440 → 12216 | 12696 → 12274 |
| `26-rune-conformance` | 7606 → 7278 | 7748 → 7420 |
| `utf8_bench` | 1680 → 1646 | 1826 → 1792 |

These links predate orders 05–06. Static RAM was unchanged in all ten links.
For a project with strict timing, test the actual bit rate and latency
on the board before adopting these settings.

The systems suite passed all 31 checks with the default flags and again
with `AVR_RELAX=1`. The monitor test samples every 100 ms and the loaded
voltage module every 250 ms so a slow host can collect a reading during
the test. The ATtiny85 test starts its short window with a pin reset
after the host has connected. It checks expiry and the later watchdog
reset separately. The examples keep their normal sampling intervals.

## Scheduler measurements

Orders 05–06 used the working source after orders 01–04 and 11 as the
baseline. The same [firmware](../tools/tests/process_turns.ino) ran on
each side with avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0. Times are
simulated microseconds for 512 turns with one worker and inboxes off.
Poll and event columns include the request. Flash and static RAM are
linked bytes for this sketch, excluding stack use.

| Target | Idle | Poll | Directed event | Flash B | RAM B |
|---|---:|---:|---:|---:|---:|
| ATmega328P | 2024 → 1640 | 6424 → 6360 | 7196 → 7488 | 2650 → 2838 | 96 |
| RP2040 | 291 → 168 | 758 → 791 | 1049 → 995 | 14348 → 14292 | 3440 |
| RP2350 | 129 → 116 | 468 → 526 | 632 → 655 | 13664 → 13632 | 3052 |

Before the change, all three chips completed zero cleanup steps and
delivered zero events in 32 turns under continuous polling. All three
now complete two cleanup steps in two turns without a tick and deliver
the queued event on turn one. Idle turns got cheaper. Directed dispatch
cost about 4% more on AVR and polling cost about 12% more on RP2350.
The [scheduler](scheduler.md#62-process_run) uses the existing poll bit
for cleanup and still checks one event after the poll pass. Private
inboxes keep their priority over the shared ring.

The [host tests](../tools/tests/process_lifecycle.c) exercise both
continuation types, names, inboxes, a wrapped queue, repeated destruction,
pool reuse, singleton devices and removal at the head and middle of a
sweep. The original host code reported idle during pending cleanup and
skipped successors with inboxes both off and on. Additional host builds
with `-O3 -flto` passed with ring sizes
4, 7, 9, 16, 255 and 256, each with and without private inboxes.
Unlink now removes old directed events from the local ring.
At this stage a full mailbox could still drop a remote destroy request.
For the subsequent fix see [order 12](#12-process-startup-and-mailbox-reuse).
In both versions a queued broadcast reached a newly registered process
before INIT with inboxes disabled. Filling the ring with broadcasts
before registration left `process_new()` reporting success with zero
INIT deliveries.

On RP2040 the idle worker on core 1 woke and finished cleanup at five
core ratios with inboxes both off and on. `61-cross-core` delivered all
three streams of 3,000 values at nine ratios. Both RP2040 shells passed
the command sequence including pause, resume and kill. In a three-second
idle run, `40-shell` slept 98.36% → 98.43% on ATmega328P and
99.74% → 99.75% on RP2040. Its flash changed from 7176 to 7268 bytes
on AVR and 19512 to 19432 bytes on RP2040, with RAM steady at 613 and
4068 bytes respectively.

## Pipe and port measurements

The same sketch with `-DTEST_PIPE_TURNS=1` times 512 write/read pairs
on a 13-byte ring with the default byte path. The seven-byte span is
`abé水`. Both transfers check the count and payload. The copy computes
the final ring index directly from the two spans, removing division
inside the critical section. In the ATmega328P disassembly the four call
sites for `__udivmodhi4` disappeared. The 32-bit division used to print
the results remains outside the timed loop. No staging buffer was added.

| Target | 1 byte, µs | 7 bytes, µs | Flash B | RAM B |
|---|---:|---:|---:|---:|
| ATmega328P | 21240 → 7316 | 31460 → 10888 | 1754 → 1684 | 42 |
| RP2040 | 1509 → 1300 | 2204 → 1830 | 12708 → 12676 | 3312 |
| RP2350 | 855 → 815 | 1140 → 1063 | 11952 → 11896 | 2924 |

The RP2350 row compares `c45c9e9` plus the benchmark with the working
source, both run on the corrected Protosim from order 08a. The flash and
timing gains come from the earlier pipe changes. The simulator fix
itself required no firmware changes. Arm GNU 14.2 and Pico SDK 2.2.0
produced the images. These times are simulator estimates.

For `52-sentinel` on ATtiny45, the three usable TX slots held only
the first three bytes of a 19-byte layout reply. The rest waited for
watchdog ticks. With 2,000 baud replay pacing and 9,600 baud software
UART the last edge on B1 moved from 49,153.511 ms to 83.048 ms from
boot. The port now retries a full device pipe on its next turn and
rechecks buffered input. The test compares the full answer with the ELF.
Flash grew from 3662 to 3670 bytes, with RAM unchanged at 157 bytes.
An intermittent layout mismatch seen once in 16 interactive trials
during development did not recur in 32 final trials.

On ATtiny85 `50-port` keeps slot handling out of the byte parser.
`__data_load_end` moved from `0x14f8` to `0x13d4`, leaving 300 bytes
before slot 0. Check with `avr-nm` and `avr-size -C --mcu=attiny85`.
The 5076 program bytes and 298 RAM bytes exclude three fuse bytes that
the old build script counted in both totals. ATtiny45 `51-keeper`
uses 4068 bytes by default and 3940 with `IPC_CONF_FAST_BYTE=1`, both
with 168 bytes of RAM. The optional build previously overflowed by
62 bytes. A failed build now stops the systems suite before a stale
ELF can run.

In the final run all 20 lifecycle and pipe checks, 14 UTF-8 checks,
33 regex checks and both 33-check systems runs passed. AVR and RP2040
passed the redraw comparisons and 19 TUI checks. The RP2040 GPIO duty
and supply tests also passed. The serial, filter and custom module
examples gave matching AVR and RP2040 output. Host ring checks cover every starting
offset and split for sizes 2 through 17 with both byte paths. The
host tests passed with GCC undefined-behavior traps. The host lacks
the AddressSanitizer runtime.

The Windows simulator under an isolated Wine prefix and Linux produced
identical UART bytes for the six single-core scheduler and pipe builds,
the ATtiny45 layout reply and the RP2040 cross-core test at 1:13.
Builds used a tracked-source export with the campaign changes applied.
Separate untracked ncurses work was left out of the RP2 build.

**Experimental RP2350.** Before Protosim 08a both pipe builds failed
at initialization. GCC used `strd r4, r4, [ip, #8]` to clear two indices,
which the simulator misread as a register list. The corrected decoder
passed both images on Linux and Windows under Wine with identical UART
bytes. The `rp2` lifecycle suite now includes the RP2350 pipe check.
Run `bash tools/test_process_lifecycle.sh rp2350-pipe` for just that
firmware and the host checks.

The rerun passed 21 lifecycle and pipe checks and 14 UTF-8 checks.
The RP2350 scheduler still delivered the queued event on its first
turn. The unmodified `40-shell` (18,268 flash bytes, 3,680 static RAM
bytes) reached its prompt on both hosts after Protosim 08a. A 100 ms
`ps` replay then returned only the prompt, including with sleep disabled.

### Protosim 08b rerun

On 12 December 2026 the Pico SDK 2.2.0 startup repair restored the
RP2350 shell's full response. Replay `40-shell` with
`--warp --uart0-in $'ps\r' --uart0-baud 115200 --run-ms 100` and
`--uart0-out` on both chips. Linux and Windows under Wine returned
the same 64 bytes, including the serial, shell, ticker and blink rows.
The same RP2350 ELF previously returned only the two-byte prompt.
At 450 ms `21-process-mcurses` still emitted 32 bytes on RP2350 and
427 bytes on RP2040. The shell trace showed the UART interrupt following
an alarm. Protosim **08c** covers delivery of IRQ 33 in isolation.

The simulator changed without rebuilding firmware between measurements.
Current RP2350 costs use `tools/lib/sketch_size.sh rp2` and exclude
the SDK heap and stack reservations. The two host builds produced
identical UART transcripts for all of these images.

| RP2350 image | Flash B | Static RAM B | Simulated measurements after 08b |
|---|---:|---:|---|
| `40-shell` | 14204 | 1976 | Process list by 100 ms |
| `21-process-mcurses` | 18096 | 1856 | First 32 bytes only |
| `process_turns` pipe | 7800 | 1204 | 512 pairs in 815 µs at 1 B and 1063 µs at 7 B |
| `process_turns` scheduler | 9552 | 1332 | Idle, poll and event batches in 116, 518 and 655 µs. Delivery on turn one |
| `utf8_bench` portable | 8000 | 1284 | Mixed length and validation in 683 and 795 µs |
| `utf8_bench` native | 8072 | 1284 | Mixed length and validation in 529 and 803 µs |

`bash tools/test_utf8.sh rp2` and `bash tools/test_process_lifecycle.sh rp2`
passed, including all ten RP2040 dual-core scheduling cases. Individual
RP2350 scan and scheduler timings changed by at most 1 µs. These are
simulator observations. No physical board was used.

### Protosim 08c rerun

On 13 December 2026 the simulator began delivering RP2350 UART0 IRQ 33
without a concurrent timer interrupt. The same [dashboard](../examples/7-text-ui/21-process-mcurses/21-process-mcurses.ino)
ELF sent 32 bytes before the fix and 427 after it in 450 simulated ms.
With `--warp --exit-on-uart 'mcurses ready' --run-ms 2000` and UART0
capture, RP2040 and RP2350 produced identical 1,219-byte streams on
Linux and Windows under isolated Wine 11.23. The 100 ms shell replay
still returned 64 bytes. RP2350 awake time fell from 14.925 to 3.233 ms.

| Image | RP2040 flash / static RAM B | RP2350 flash / static RAM B |
|---|---:|---:|
| `21-process-mcurses` | 19,372 / 2,220 | 18,104 / 1,856 |
| `40-shell` | 15,320 / 2,340 | 14,204 / 1,976 |

The dashboard includes the order 09 cursor fix. No firmware changed
between the two simulator runs. Both hosts retained the same native
UTF-8, pipe and scheduler timings on each chip. The queued event still
arrived on turn one. With the new Linux simulator,
`bash tools/test_process_lifecycle.sh rp2` and `bash tools/test_utf8.sh rp2`
passed all 18 lifecycle and 10 UTF-8 checks, including ten RP2040
dual-core cases. Example 22 on RP2350 uses polled TX. At this stage
it stopped after 25 bytes on both hosts. See the [subsequent
M33 fixes](#rp2350-terminal-rendering).

## Reproduction gates

Set `PROTOSIM` to the companion executable and `PICO_SDK_PATH` to a
Pico SDK 2.x checkout. Include both cross-compilers in `PATH`. Use the
tracked source plus the changes under test for reproducible builds. The
RP2 builder compiles every source under `src`. Run PTY suites one at a time.

```sh
bash tools/test_utf8.sh avr rp2
bash tools/test_process_storage.sh avr
bash tools/test_memory.sh avr rp2
bash tools/test_loader_memory.sh
bash tools/test_process_lifecycle.sh avr rp2
bash tools/test_serial_flush.sh
bash tools/test_serial_tx.sh avr rp2
node tools/tests/line_tcp.mjs
bash tools/test_regex.sh avr rp2
bash tools/test_regex_bench.sh avr rp2
python3 tools/tests/regex_reference.py --dfa
python3 tools/tests/regex_reference.py --backrefs
bash tools/test_tui.sh
bash tools/test_systems.sh
AVR_RELAX=1 bash tools/test_systems.sh
bash tools/test_rp2.sh
```

With a matching host sanitizer runtime, `SANITIZE=1 bash tools/test_utf8.sh`
checks exact-size allocations. For a baseline comparison, copy only the
benchmark into a clean baseline export and use the same build tools and
simulator. Never compare a failed checksum or missing completion marker.
