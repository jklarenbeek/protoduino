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
| 08 | 01, 06 | Ready | Follow the [generated DFA campaign](regex.md#campaign-for-a-generated-dfa). Retain UTF-8 in the pipe and compare flash, per-stream workspace and worst-case turn cost against the Thompson engine. |
| 09 | 01, 06 | Ready | Evaluate optional screen diffs from the [TUI roadmap](tui-roadmap.md). Verify cell widths, partial UTF-8 at wraps, display equivalence and bytes sent. Existing sketches must still build without a screen buffer. |
| 10 | 01–04 | Needs hardware | Compare simulator estimates to board counters on a larger AVR and RP2. Check RP2 concurrent execution, unaligned spans and UART latency under load. |
| 11 | Protosim 03 | Verified under Wine | Connect the host tools over raw loopback TCP. Test binary frames, invalid endpoints and disconnects. Use `talk.mjs` to start `upper` on both the ATmega328P and RP2040 shell and check `HELLO`. |
| 12 | 05–06 | Ready | Resolve PD03 and the rest of PD04. Exercise registration against a full ring, a pending broadcast and a poll before INIT. Check mailbox overflow and old remote mail across pool reuse and module unload. Require a defined startup result and no stale deliveries, with bounded work in interrupts. |
| 13 | 06 | Ready | Recheck PD15 with more bytes than fit in the hardware serial TX ring, no tick and a slow consumer. Require exact output, continued event progress and sleep after draining. |
| 14 | 05–06 | Ready | Recheck PD21. Reach a raised error handler with no external wake and no extra post from the application. Retain the loader workaround until the test passes. |

Take Protosim **05** next, then return to Protoduino **08**. Keep the
remaining RP2350 shell and dashboard work in Protosim **08b–08c**.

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
probe used polled UART. Protosim **08b–08c** still need SDK startup and
interrupt checks. All times are simulator estimates.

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
Order 12 covers startup and traffic that can still arrive from another
core. In particular a full mailbox can drop a remote destroy request.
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
bytes) now reaches its prompt on both hosts. A 100 ms `ps` replay
still returns only the prompt, including with sleep disabled. Protosim
08b–08c track SDK initialization and interrupt delivery. No physical
board was used.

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
node tools/tests/line_tcp.mjs
bash tools/test_regex.sh avr rp2
bash tools/test_tui.sh
bash tools/test_systems.sh
AVR_RELAX=1 bash tools/test_systems.sh
bash tools/test_rp2.sh
```

With a matching host sanitizer runtime, `SANITIZE=1 bash tools/test_utf8.sh`
checks exact-size allocations. For a baseline comparison, copy only the
benchmark into a clean baseline export and use the same build tools and
simulator. Never compare a failed checksum or missing completion marker.
