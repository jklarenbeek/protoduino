# Protoduino library campaign

## Router

The [circuit lessons](../examples/README.md#circuit-lessons) cover all eight
tracks. Their simulator results are separate from physical acceptance for
orders 03a and 03c.

Work alongside the [optimization campaign](optimization-campaign.md).
The [button and encoder checks](#02-evidence-13-december-2026),
[shared I²C checks](#03-evidence-13-december-2026),
[SPI checks](#03b-evidence-13-december-2026),
[record checks](#04-evidence-13-december-2026) and
[settings checks](#05-evidence-13-december-2026) passed in simulation.
Protosim **07** verified CLI and MCP diagnostics. Protosim **10**
verified the packaged servers. [Shared messages and direct routes](#11-and-11a-evidence-13-december-2026)
passed **11** and **11a** in simulation. [Fixed-point PI control](#07-evidence-13-december-2026)
passed **07** on seven simulated targets. The [shell campaign](shell-campaign.md) passed SH01–SH10. [Orders 06 and 08](#06-and-08-shared-device-checks) passed with simulated
devices. [Orders 09 and 10](#09-and-10-streamed-input) passed on four simulated targets.
[Order 11b](#11b-topic-delivery) passed in simulation. The remaining library gates concern physical buses.
The [GPIO I²C and native SPI drivers](#03a-and-03c-controller-checks) are available.
Use the [board verification campaign](board-verification.md) for
**03a** and **03c**. The simulator controls and trace checks passed.
Both orders still require physical captures.
The [generated UTF-8 matcher](optimization-campaign.md#generated-dfa-and-interrupt-polls)
passed optimization order **08** in simulation.

For each library, start with a sketch and its smallest useful standalone
function. Add a process adapter only where scheduling or IPC helps.
Measure flash, static RAM and the longest observed scheduler turn with the
feature disabled and enabled. Use a slow consumer and an interrupted
operation to check ownership. Keep UTF-8 in the pipe and release borrowed
spans before returning to the scheduler. Publish a small example and a
repeatable test with each feature.

| Order | Depends on | Status | Work and acceptance gate |
|---|---|---|---|
| 01 | Optimization 05–06 | Verified in simulation | [Share the AVR ADC](adc.md) across `sense` and `vcc`. Keep the ATtiny path. Show event progress, cancellation and correct samples with two clients. |
| 02 | None | Verified in simulation | [Debounce buttons](buttons.md) using timestamped levels. Make hold, repeat and quadrature decoding optional. Replay bounce, wraparound, simultaneous inputs and missed transitions. Check the standalone cost on ATtiny. |
| 03 | Optimization 05–06 | Verified with a fake controller | [Share a nonblocking I²C bus](i2c.md). Test timeouts, missing devices, repeated starts, contention and cancellation. |
| 03a | 03 | Driver tested in simulation, board open | Use the GPIO controller. Check START, repeated START, final NACK, STOP and recovery on a board. Repeat the contention, cancellation and timeout tests with real peripherals. |
| 03b | Optimization 05–06 | Verified in simulation | [Share an SPI bus](spi.md) independently of I²C. Check full-duplex bytes, chip-select lifetime, settings changes between clients and cancellation during a delayed transfer. |
| 03c | 03b | Drivers tested in simulation, board open | Repeat SPI loopback on a board. Capture SCK, MOSI, MISO and both selects. Check modes, rate limits, cancellation mid-byte and the next client's first byte with real peripherals. Measure hardware controller drivers separately. |
| 04 | Optimization 01, 03–06 | Verified in simulation | Extract [bounded record parsing](records.md) from the UTF-8 regex pipe. Test CRLF, four-byte characters split across a ring, oversized input and recovery. Keep binary framing and CRC optional. |
| 05 | Protosim 05 | Verified in simulation | Extend `sys/settings.h` with optional [recoverable writes](settings.md). Interrupt each write step. On reboot accept only the complete old or new record. Preserve the existing EEPROM format by default. |
| 06 | 03 | Verified in simulation | Read an environmental sensor without holding the bus during conversion. Check calibration, another client's progress during a delayed conversion and recovery after a missing response. |
| 07 | 01 | Verified in simulation | Add [fixed-point PI control](pi.md) beside `smooth`, `limit` and `curve`. Check saturation, integral windup and variable sample intervals against reference traces. |
| 08 | 03 | Verified in simulation | Drive a small display in bounded transfers. Compare page output and required RAM with a full framebuffer and exercise a delayed display. |
| 09 | 04 | Verified in simulation | Parse selected fields from streamed key-value, CSV and JSON input. Check escaping, split UTF-8, numeric overflow and configurable depth. |
| 10 | 04 | Verified in simulation | Start with one selectable serial protocol. Replay valid and damaged NMEA sentences or Modbus RTU frames with realistic timing and verify recovery. |
| 11 | Optimization 05–06 | Verified in simulation | [Share a message](messages.md) among independent readers. Preserve UTF-8 bytes, bound wakeups, handle pressure and cleanup, and test shell and cross-core delivery. |
| 11a | 11 green | Verified in simulation | Add [direct routes](messages.md#direct-routes) without a channel. Expose partial delivery. Check two readers on ATtiny25/45/85 and mixed builds. |
| 11b | 11 | Verified in simulation | Route numeric topics from multiple publishers through a broker. Budget deliveries per turn, retain upstream loans correctly and test slow readers, cancellation and topic isolation. |

## 01 evidence, 12 December 2026

The [timing sketch](../tools/tests/adc.ino) posts a sample request and
an observer event 16 times. Each input is 2.5 V at a simulated 5 V supply.
Every reading was 127. The observer previously ran after all 16 results.
With `ADC_CONF_ASYNC=1` it ran before the result on all 16 requests. The
test sends no further tick while a reading is pending.

| Target at 16 MHz | Longest observed turn µs | Total for 16 readings µs | Flash B | Static RAM B |
|---|---:|---:|---:|---:|
| ATmega328P | 1176 → 48 | 18924 → 20016 | 3280 → 3592 | 186 → 195 |
| ATmega2560 | 1172 → 48 | 18956 → 20024 | 3434 → 3746 | 186 → 195 |

Left values are the original synchronous path at `68563b2`, reproduced
with the default in order 01. Right values include one bus and one client.
Total time includes polling and the observer. The 4 µs timer resolution
limits precision. Here shorter turns cost 312 flash bytes, 9 RAM bytes
and about 6% more elapsed time. The converter stays active between turns.

After the interrupt poll fix in optimization **08**, all 15 ADC checks
passed again. The timing builds grew by 14 flash bytes on both AVRs
with unchanged RAM. The longest asynchronous turn was still 48 µs.
The 16 asynchronous readings took 20,064 µs on ATmega328P and 20,336 µs
on ATmega2560. The measurements below record the original library run.

The [ownership test](../tools/tests/adc_shared.ino) passed with private
inboxes on and off on both parts. It covers clock wrap, contention, pause
and resume, full pipes, disconnects, channel changes and cancellation of
either a waiter or the owner. A one-byte pipe held the first character
of a voltage report. A second sensor finished its sample before the
reader drained the complete `5.0V\r\n` line one byte at a time.

The test also exposed a separate ATmega2560 error.
`sense_supply()` selected differential input 14. It now shares reference
channel 30 with `vcc` and returns 50 at 5 V.

The standalone C probe at 8 MHz sampled a stable input with no extra
settling delay. It returned 511 on ATtiny25, 45 and 85. From reset through
the result store, the ATtiny25 took 3947 simulated cycles and 158 flash
bytes. The other two took 3949 cycles and 162 flash bytes. Each used
7 static RAM bytes including the result. All nine default builds of
`51-keeper`, `52-sentinel` and `53-regulator` retained their flash and
RAM totals. All 33 systems checks passed. The [RP2 suite](../tools/test_rp2.sh)
passed all 37 checks, including 15 byte-for-byte AVR and RP2040 transcript
comparisons and nine schedules for the two-core message and pipe tests.

The [two-pipeline example](../examples/4-modules/35-shared-adc/35-shared-adc.ino)
ran for 900 simulated ms. Inputs changed at 240 and 480 ms.

| Target | Flash B | Static RAM B | Three UART lines | LED changes after input transitions |
|---|---:|---:|---|---|
| ATmega328P | 5432 | 549 | `5.0V` | 241.863 and 481.886 ms |
| ATmega2560 | 5626 | 549 | `5.0V` | 241.871 and 481.926 ms |
| RP2040 | 12000 | 2240 | `3.3V` | 240.503 and 480.504 ms |
| RP2350 | 11164 | 1876 | `3.3V` | No simulated GPIO output observed |

The existing `32-sensor` example with a 50 ms interval produced identical
UART bytes in 200 ms before and after the edit. RP2040 stayed at
10,852 flash and 2,068 RAM bytes. RP2350 stayed at 10,128 and 1,704.
Only the line numbers used by protothread continuations changed in the
binary images.

Run `bash tools/test_adc.sh avr rp2` for the 15 ADC checks. Linux Protosim
and the Windows build under an isolated Wine 11.23 prefix agreed on UART
bytes for the four timing images, four ownership tests and four example
images. Both hosts produced the same pin logs. All three ATtiny results
and cycle counts matched.

### GPIO recheck, 13 December 2026

With Protosim order **08**, the [ADC test](../tools/test_adc.sh) now
requires both GP25 transitions on RP2350. Run it with the updated
simulator using `PROTOSIM=../protosim/bin/protosim bash tools/test_adc.sh avr rp2`.
All 15 checks passed. The two unchanged `35-shared-adc` images built
from `e73b094` with Arm GNU 14.2 and Pico SDK 2.2.0 gave identical
pin traces on Linux and the Windows simulator under isolated Wine.

| Target | Flash B | Static RAM B | GP25 falls | GP25 rises |
|---|---:|---:|---:|---:|
| RP2040 | 12328 | 2240 | 240.509 ms | 480.509 ms |
| RP2350 | 11492 | 1876 | 240.445 ms | 480.445 ms |

Protosim `711aa68` emitted no RP2350 edges with that same ELF.
Each run still delivered three `3.3V` lines. No firmware changes were
needed. Order **02** uses timed `--pin-set` transitions on GP2.
Tools were avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0. No physical
board or native Windows installation was tested.

## 02 evidence, 13 December 2026

The raw input toggled the LED six times during one press and release.
The [36-button sketch](../examples/4-modules/36-button/36-button.ino)
replays the same sequence with a 1 ms tick. The active-low pin starts
high and changes level at 10, 12, 14, 40, 42 and 44 ms. A zero delay
reproduced all six changes. A 10 ms debounce produced exactly two.

| Target | Input and LED | On at ms | Off at ms | Flash B | Static RAM B |
|---|---|---:|---:|---:|---:|
| ATmega328P | PD2 and PB5 | 24.293 | 54.401 | 2934 | 122 |
| ATmega2560 | PE4 and PB7 | 24.320 | 54.426 | 3094 | 122 |
| RP2040 | GP2 and GP25 | 24.075 | 54.075 | 9156 | 1712 |
| RP2350 | GP2 and GP25 | 24.036 | 54.036 | 8592 | 1348 |

The [scheduler probe](../tools/tests/button_bench.ino) measured 128
`process_run()` calls at 1 ms intervals. It timed the source, clock read
when needed, event write and a second process. That process received every
tick. The probe checked the bytes after each turn. The three values in each
cell represent raw edges without the module, 10 ms debounce, then debounce
with a 6 ms hold and 8 ms repeat. The two rounds each yielded six, two and
four events respectively. AVR time resolution was 4 µs at 16 MHz, RP2 1 µs.

| Target | Longest turn µs | Total µs | Flash B | Static RAM B | Source instance B |
|---|---:|---:|---:|---:|---:|
| ATmega328P | 40 / 84 / 88 | 3940 / 6328 / 7812 | 3326 / 3486 / 3712 | 187 / 192 / 199 | 21 / 26 / 33 |
| ATmega2560 | 44 / 84 / 92 | 4092 / 6500 / 8004 | 3486 / 3646 / 3874 | 187 / 192 / 199 | 21 / 26 / 33 |
| RP2040 | 5 / 6 / 6 | 358 / 434 / 478 | 10272 / 10476 / 10588 | 1736 / 1740 / 1748 | 44 / 48 / 56 |
| RP2350 | 3 / 3 / 4 | 268 / 285 / 346 | 9668 / 9856 / 9984 | 1372 / 1376 / 1384 | 44 / 48 / 56 |

In the basic RP2 probe, defining `BUTTON_CONF_NOW()` as `millis()`
pulled in a 64-bit divider. On RP2350 the divider ran from SRAM.
Converting the same microsecond clock in 16-bit digits saved 856 flash
and 896 static RAM bytes on RP2350 and reduced the 128 turns from 312
to 285 µs. RP2040 saved 1048 flash bytes with unchanged RAM and went
from 444 to 434 µs. The savings depend on whether the rest of the sketch
already links that divider.

The [standalone C probe](../tools/tests/button_tiny.c) sampled the same
64 levels over a 16-bit clock wrap without a scheduler. At 8 MHz the
ATtiny25 took 1326 cycles from reset to the end of the raw replay and
1920 with debounce. Flash grew from 126 to 186 bytes. ATtiny45 and 85
took 1328 and 1922 cycles with 130 and 190 flash bytes. Each went from
2 to 4 static RAM bytes including the result byte. All three reported
six raw and two confirmed edges.

The [C and C++ tests](../tools/tests/button.c) replayed all 1024
ten-sample histories at six delays, checked the time conversion around
word boundaries and exercised hold, repeat, reversals and missed encoder
steps. The [process test](../tools/tests/button_process.c) ran with
inboxes and timing independently on and off. Two simultaneous presses,
a one-byte pipe, a paused source, disconnect and reuse during debounce
all passed. The source holds no borrowed span between ticks.

Run `PROTOSIM=../protosim/bin/protosim bash tools/test_button.sh host avr rp2`.
All 31 checks passed with avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0.
The timed probe UART bytes and the 10 ms example LED traces matched on
Linux and Windows Protosim under an isolated Wine 11.23 prefix for all
four targets. The 15 ADC checks and 35 checks from
`bash tools/test_process_lifecycle.sh avr rp2350-pipe` passed. These are
simulator measurements. Physical switches, encoders and boards remain
untested.

## 03 evidence, 13 December 2026

The [timing sketch](../tools/tests/i2c_bench.ino) reproduces the cost of
waiting inline for a simulated device with a 1500 µs response time.
The second process received no turns during any of eight blocking reads.
With the [I²C process](../src/mod/i2c.h) it ran twice during each wait.
All three modes delivered 64 broadcasts at a nominal 1 ms interval.

Values below are **disabled / blocking / queued**. The first mode keeps
both processes and skips device work. The second waits for the byte in
one scheduler turn. The third sends a register number, uses a repeated
START and reads the byte through a delayed driver. Total time sums the
64 calls to `process_run()`. It excludes submission and time between
turns. Timer resolution was 4 µs on the 16 MHz AVRs and 1 µs on RP2.

| Target | Longest turn µs | Total µs | Flash B | Static RAM B |
|---|---:|---:|---:|---:|
| ATmega328P | 28 / 1528 / 48 | 1508 / 13664 / 2468 | 2678 / 2776 / 3720 | 189 / 194 / 230 |
| ATmega2560 | 28 / 1532 / 48 | 1544 / 13720 / 2556 | 2832 / 2930 / 3880 | 189 / 194 / 230 |
| RP2040 | 3 / 1503 / 4 | 147 / 12157 / 216 | 9724 / 9820 / 10704 | 1696 / 1704 / 1756 |
| RP2350 | 2 / 1502 / 3 | 128 / 12127 / 176 | 9128 / 9216 / 10128 | 1332 / 1340 / 1392 |

The queued mode trades response latency for shorter scheduler turns.
It completes on the seventh tick including two readiness checks and
STOP. The worker grew from 16 to 32 bytes on AVR and from 32 to 56 on
RP2. Each additional request takes 18 bytes on AVR or 28 on RP2 plus
its caller-owned buffers. The [standalone C probe](../tools/tests/i2c_tiny.c)
received a NACK at address `0x49` then read 42 from register 3 at
`0x48`. At 8 MHz the ATtiny25 reached the result in 1755 simulated
cycles using 960 flash bytes. ATtiny45 and 85 took 1757 cycles and
964 flash bytes. All three used 56 static RAM bytes for the complete
probe with two requests.

The [C99 and C++11 tests](../tools/tests/i2c.c) checked 45 combinations
of payload lengths and readiness delays including 255-byte transfers.
They exercised in-place replies, cancellation, queue order, clock wrap,
timeout, address and data NACKs, lost arbitration and reuse after errors.
The [scheduler test](../tools/tests/i2c_process.c) ran with inboxes and
pipelines independently enabled and disabled. A second request finished
while the first client's output pipe was full. The reader subsequently
recovered all four UTF-8 bytes. Destruction released an active request
and each waiter without additional ticks.

Run `PROTOSIM=../protosim/bin/protosim bash tools/test_i2c.sh host avr rp2`.
All 25 checks passed with avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0.
The queued probe and [37-i2c](../examples/4-modules/37-i2c/37-i2c.ino)
produced identical UART output on Linux and Windows Protosim under an
isolated Wine 11.23 prefix on all four targets. The example returned
`32 34 c2 b0 43 0a` in hex. The 35 scheduler lifecycle, 31 button and
15 ADC checks passed again. These measurements cover a software device.
See **03a** for the GPIO driver and outstanding electrical checks.

## 03b evidence, 13 December 2026

The [SPI timing sketch](../tools/tests/spi_bench.ino) ran eight one-byte
exchanges over 64 broadcasts at a nominal 1 ms interval. The fake controller
delayed each response by 1500 µs. A second process got zero turns during
blocking exchanges and 16 during queued exchanges. Both processes received
all 64 broadcasts. The queue completed each exchange in five ticks including
selection, two polls and release.

Values are **disabled / blocking / queued**. The first mode retains both
processes and skips the transfer. Total time sums the 64 `process_run()`
calls, excluding submission and time between turns. Timer resolution was
4 µs on the 16 MHz AVRs and 1 µs on RP2.

| Target | Longest turn µs | Total µs | Flash B | Static RAM B |
|---|---:|---:|---:|---:|
| ATmega328P | 28 / 1532 / 48 | 1508 / 13664 / 2380 | 2682 / 2784 / 3850 | 193 / 198 / 243 |
| ATmega2560 | 28 / 1532 / 48 | 1544 / 13724 / 2428 | 2836 / 2938 / 4008 | 193 / 198 / 243 |
| RP2040 | 3 / 1503 / 4 | 147 / 12157 / 202 | 9728 / 9824 / 10720 | 1696 / 1704 / 1764 |
| RP2350 | 2 / 1502 / 3 | 128 / 12127 / 160 | 9132 / 9220 / 10076 | 1332 / 1340 / 1400 |

The [worker](../src/mod/spi.h) grew from 16 to 33 bytes on AVR and from
32 to 60 on RP2. Each request needs 20 bytes on AVR or 32 on RP2 plus
its buffers and device settings. The [standalone C probe](../tools/tests/spi_tiny.c)
cancelled a delayed exchange before a second client exchanged a byte in
place. All three 8 MHz ATtinys returned 42 and used 75 static RAM bytes
for the complete probe. ATtiny25 took 1813 simulated cycles from reset
to the result and used 1134 flash bytes. ATtiny45 and 85 took 1815 cycles
and used 1138 flash bytes each.

The [queue tests](../tools/tests/spi.c) ran 72 combinations of length,
buffer layout and poll count in C99 and C++11. They covered 65,535-byte
requests, wraparound, failed commands and cancellation before or during
each phase. The [GPIO tests](../tools/tests/spi_soft.c) checked both bit
orders in all four modes, including a delayed edge and an interrupted
byte. The [scheduler test](../tools/tests/spi_process.c) passed with inboxes
and pipelines independently enabled and disabled. A second request finished
with a full one-byte output pipe. The reader recovered all four UTF-8 bytes.
Destroying a client during its second byte released the bus for its peer.

The [38-spi example](../examples/4-modules/38-spi/38-spi.ino) used the
software driver at a 1 ms tick. Two four-byte requests took 140 ticks.
Loopback produced `53 50 49 20 e2 9c 93 0a` on UART0. The GPIO build drove
separate selects and sent the same bytes in modes 0 and 3. The
[trace decoder](../tools/tests/spi_pins.awk) counted 64 clock edges per
select and recovered the eight MOSI bytes. Holding MISO high returned
eight `ff` bytes. These measurements cover simulated pins. Physical timing,
peripheral recovery and the native controller tests are tracked in **03c**.

| Target | Loopback flash / RAM B | GPIO flash / RAM B |
|---|---:|---:|
| ATmega328P | 3548 / 185 | 3600 / 184 |
| ATmega2560 | 3716 / 185 | 3768 / 184 |
| RP2040 | 10176 / 1772 | 10320 / 1772 |
| RP2350 | 9556 / 1416 | 9668 / 1416 |

Run `PROTOSIM=../protosim/bin/protosim bash tools/test_spi.sh host avr rp2`.
All 31 checks passed with avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0.
The host tests also passed with undefined behavior checks. Linux Protosim
and the Windows executable under an isolated Wine 11.23 prefix matched
on all 12 UART transcripts for queued timing, loopback and GPIO, including
the four sets of GPIO transition timestamps. The 35 scheduler lifecycle
and 25 I²C checks passed again.

## 04 evidence, 13 December 2026

At `3df9dc0`, [34-regex](../examples/4-modules/34-regex/34-regex.ino)
returned `0101` for four valid temperature readings alternating CRLF and
LF at 115200 baud. The anchored pattern saw the CR as payload. The
default still gives `0101`. With `REGEX_PIPE_CONF_CRLF=1` and
`REGEX_PIPE_CONF_MAX_BYTES=16`, all four targets returned `1111`, then
`!1` for an oversized reading followed by a valid one.

The [record reader](records.md) and regex pipe share the boundary scan.
The matcher still validates its own input. No payload buffer, binary
framing or CRC is required. The table shows flash and static RAM in bytes
for one-core Thompson builds with `IPC_CONF_FAST_BYTE=1`. Default RAM
stayed constant. Default flash changed by 0 bytes on AVR, +24 on RP2040
and −8 on RP2350.

| Target | Original | New default | CRLF and 16-byte limit |
|---|---:|---:|---:|
| ATmega328P | 6718 / 532 | 6718 / 532 | 6838 / 534 |
| ATmega2560 | 7588 / 536 | 7588 / 536 | 7708 / 538 |
| RP2040 | 13368 / 2196 | 13392 / 2196 | 13488 / 2200 |
| RP2350 | 12476 / 1832 | 12468 / 1832 | 12556 / 1836 |

The [scheduler test](../tools/tests/records_bench.ino) ran 64 broadcasts
at 1 ms intervals. One process drained four bytes per turn and another
received all 64 events. The enabled build validated 32 copies of
`ab🌍\r\n`, each split inside the four-byte character. Each pair below
shows **drain only / validate in place**. Timing covers `process_run()`
including both processes. Resolution was 4 µs on AVR and 1 µs on RP2.

| Target | Longest turn µs | Total µs | Flash B | Static RAM B |
|---|---:|---:|---:|---:|
| ATmega328P | 36 / 52 | 1896 / 3212 | 3062 / 3524 | 197 / 203 |
| ATmega2560 | 36 / 56 | 1960 / 3268 | 3216 / 3678 | 197 / 203 |
| RP2040 | 4 / 7 | 256 / 389 | 10256 / 10792 | 1724 / 1732 |
| RP2350 | 3 / 4 | 192 / 256 | 9620 / 10068 | 1360 / 1368 |

Keeping only the lead byte and remaining continuation count reduced
reader state from 11 to 6 bytes on AVR and from 16 to 8 bytes on RP2.
Compared with the first build using a full scalar decoder, the longest
observed turn fell by 12 µs on each AVR, rose by 1 µs on RP2040 and
stayed at 4 µs on RP2350. The [ATtiny probe](../tools/tests/records_tiny.c)
received one byte per call and recovered from an oversized line before
accepting `🌍`. The complete 8 MHz probe used 21 static RAM bytes and
476 flash bytes on ATtiny25 or 480 on ATtiny45 and ATtiny85.

The [host tests](../tools/tests/records.c) compared all 65,536 initial
byte pairs and all later continuation values with the existing decoder.
They covered C99, C++11, zero limits, embedded NUL, reset during a partial
character, truncated and malformed UTF-8, and every start offset and
budget from 1 through the ring size for rings of 2–11 bytes. The
[regex pipe test](../tools/tests/regex_pipe.c) passed 24 configurations
across three engines, both inbox and forwarding settings and two line
modes. One usable input byte and one operation per turn forced retries.
A paused reader and a slow output preserved accepted lines byte for byte.

An independent replay with Python's strict UTF-8 decoder and seed 1706
agreed on 30,000 records, including 5,708 valid lines, 11,084 malformed
lines and 13,208 limit errors. Extra host checks with undefined behavior
and bounds traps covered NUL and semicolon delimiters and payload limits
of 255, 256 and 65,535 bytes. The compiler rejected a non-LF delimiter
with CRLF enabled and limits outside the supported range.

Run `bash tools/test_records.sh host avr rp2` and
`bash tools/test_regex.sh avr rp2` with `PROTOSIM` set to the simulator.
The builds used avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0. Linux
and the Windows executable under an isolated Wine prefix agreed on all
eight UART captures for the enabled timing test and
[39-records](../examples/4-modules/39-records/39-records.ino). The sketch
returned `04358+!2` at 9600 baud on every target. All 35 scheduler
lifecycle checks passed again. These measurements cover simulation.

## 05 evidence, 13 December 2026

The original AVR layout accepts a record as soon as the trailing mark
matches. On an erased simulated ATmega328P, stopping a first high-to-low
update after the mark and one payload byte left `ff ff 3c 5d`. The reader
returned `ff ff 3c` in place of the defaults or complete new record.
The [optional writer](settings.md) preserves the previous slot while
programming one byte per step. Existing sketches keep the original layout.

Run `bash tools/test_settings.sh host avr` with `PROTOSIM` set to the
simulator. The [C99 and C++11 model](../tools/tests/settings.c) substituted
all 256 values for each byte in flight, delayed readiness, cancelled
at every step and rejected a second writer. It checked one-bit damage in
each slot field, neighbors, 260 consecutive single-field updates and
generation wrap. The host test also passed with undefined behavior and
bounds traps. A three-setting layout fits at 1012 on the ATmega328P.
The compiler rejected 1013, a negative address and a wrapping address.

The [reset fixture](../tools/tests/settings_reset.c) stopped before
the first step and after each of seven steps. A simulated brown-out at
2 ms rebooted the reader after zero, one or two prior commits. All 24
cases per host recovered defaults or the previous complete record up to
the final commit, then the new record. Linux and the Windows executable
under isolated Wine agreed on the breakpoint values and run results.

The [timing sketch](../tools/tests/settings_bench.ino) saves three
values every 64 ms and reads them back together. The observer saw
all 192 broadcasts at 1 ms spacing. Each column compares the original
layout with recovery enabled. Both hosts returned identical UART bytes.

| Target at 16 MHz | Flash B | Static RAM B | Total dispatch µs | Longest turn µs |
|---|---:|---:|---:|---:|
| ATmega328P | 2836 → 3472 | 173 → 187 | 4896 → 5628 | 36 → 108 |
| ATmega2560 | 2990 → 3624 | 173 → 187 | 5064 → 5652 | 40 → 108 |

The writer occupies 12 bytes and the shared reservation two. Selecting
one snapshot for all three fields reduced the enabled maximum from
240 and 248 µs respectively to 108 µs. The timer resolves 4 µs. The
simulator makes EEPROM ready immediately. The host model checks progress
while busy. Physical write times, endurance and power loss need a board.

The [LED sketch](../examples/5-systems/44-settings/44-settings.ino) passed
port level, range and power-cycle checks with avr-gcc 15.3. On ATmega328P
its level 2 build went from 4604 to 5220 bytes of flash and 464 to 478
bytes of RAM. Level 1 refused writes. Level 2 refused raw writes with
recovery enabled. All 33 existing systems checks passed. Across the nine
default ATtiny25/45/85 appliance builds, static RAM was unchanged and
flash stayed equal or fell by 2 to 22 bytes. With recovery enabled,
the ATtiny85 keeper, sentinel and regulator each retained a changed
setting over the two-pin port after a power cycle. Their flash and
static RAM costs were 5844/306, 4970/298 and 5536/304 bytes respectively.

## 07 evidence, 13 December 2026

The [cooling replay](../examples/4-modules/39a-pi/39a-pi.ino) holds the
reading at 136 for 1,024 ms with a target of 128. The existing linear
`curve` returned 16 for all five samples. The [PI controller](pi.md)
returned 16, 17, 20, 24 and 32. Two readings of 255 then drove both
commands to 200. A comparison integrator that limited only the final
output stayed at 200 through the rest of the trace, even below target.
Accumulating only the correction that fit let PI return to 16 at the
target and reach zero after two lower readings.

Run `bash tools/test_pi.sh host avr rp2` with `PROTOSIM` pointing to the
simulator. The [host model](../tools/tests/pi_control.c) compared 131,072
updates and the retained bias against a double-precision reference in
C99 and C++11. It also checked fractional carry, both directions, invalid
limits and the 32,767 ms cutoff. The [process test](../tools/tests/pi_process.c)
covered time wrap, 20 blocked ticks, a second writer taking the last
slot, disconnect, pause, cancellation and reuse with both inbox settings.
No blocked write consumed the pending input or changed the integral.

The [scheduler benchmark](../tools/tests/pi_bench.ino) compares `curve`
with `pi` at the same proportional gain of two and output limits of
0 and 200. Each pair below gives the curve result followed by PI.
All 64 calls to `process_run()` dispatched a second process in the same
turn and returned to idle. The sample intervals cycled through 2, 4,
6 and 8 ms. Times cover dispatch only. The timer resolves 4 µs on
16 MHz AVR and 1 µs on RP2.

| Target | Flash B | Static RAM B | Total µs | Longest turn µs | Stage B |
|---|---:|---:|---:|---:|---:|
| ATmega328P | 3782 → 4278 | 224 → 236 | 4608 → 8160 | 84 → 132 | 35 → 45 |
| ATmega2560 | 3942 → 4438 | 224 → 236 | 4752 → 8368 | 84 → 136 | 35 → 45 |
| RP2040 | 10796 → 11188 | 1760 → 1772 | 432 → 451 | 7 → 8 | 64 → 76 |
| RP2350 | 10104 → 10528 | 1396 → 1408 | 258 → 320 | 5 → 5 | 64 → 76 |

The first PI build used `millis()` on RP2. On RP2350 that linked a
64-bit divider into SRAM. The [shared conversion](../src/lib/math/time_units.h)
computes milliseconds in 16-bit digits. Compared with that first PI
build, it saved 856 flash bytes and 896 static RAM bytes on RP2350 and
reduced total dispatch from 335 to 320 µs. RP2040 saved 1,024 flash
bytes with unchanged RAM and went from 468 to 451 µs. Savings depend
on what the sketch already links. The button path computes only the
last digit. `bash tools/test_button.sh host avr rp2` passed, including
12,288 clock comparisons for both widths. RP2 button sizes, timing and
pin traces matched the baseline.

The [standalone replay](../tools/tests/pi_tiny.c) uses the same 64 inputs
with explicit intervals. At 8 MHz the cycle count includes startup and
the trace checksum through the final breakpoint.

| Target | Flash B | Static RAM B | Cycles |
|---|---:|---:|---:|
| ATtiny25 | 196 → 494 | 10 → 14 | 6269 → 29084 |
| ATtiny45 and ATtiny85 | 200 → 498 | 10 → 14 | 6271 → 29086 |

The 12 UART commands from `39a-pi` matched on both ATmegas and both
RP2s. These are Linux simulation results with Protosim `7c2732d`,
avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0. A physical control loop
still needs its own gain and stability checks.

## 11 and 11a evidence, 13 December 2026

At `855e705`, a second `join ticker upper` replaced `ticker > blink`
on ATmega328P and RP2040. Four directed posts before dispatch filled
the default three usable queue entries. A broadcast reached every
active process and a paused consumer missed it. The [message shell](messages.md)
keeps pipe wiring intact and lets the producer target specific readers.

Order **11** passed before starting **11a**. The first run used a queued
tick on each of 64 turns. With two readers and a two-slot channel, all
64 ticks and 32 deliveries completed on both ATmegas and both RP chips.
The [scheduler test](../tools/tests/ipc_messages.c) covers full queues,
late joins, loans held over teardown, slot reuse, wakeups after release,
round-robin input and forwarding the same UTF-8 data into a second ring.
The [direct post test](../tools/tests/ipc_routes.c) admitted two of three
posts into two free slots, including with prefilled private inboxes.

### Comparing the transports

The final [benchmark](../tools/tests/ipc_bench.ino) uses the same
64 turns at 1 ms intervals in all builds. Each group of four turns
includes two queued ticks and one producer poll. This leaves two event
turns for direct posts. Both enabled builds delivered all 16 publications
to both readers, alongside all 32 ticks. Values within each cell are
**off / shared / direct**. The enabled totals include the sample and
its descriptor. The shared build has two slots and two reader records.
The direct build reserves two routes.

| Target | Flash B | Static RAM B | Total dispatch µs | Longest turn µs |
|---|---:|---:|---:|---:|
| ATmega328P | 2642 / 4408 / 3222 | 187 / 239 / 211 | 1276 / 3320 / 1964 | 40 / 156 / 64 |
| ATmega2560 | 2796 / 4562 / 3374 | 187 / 239 / 211 | 1308 / 3396 / 2000 | 44 / 160 / 68 |
| RP2040 | 9760 / 11684 / 10492 | 1732 / 1808 / 1748 | 128 / 322 / 209 | 5 / 16 / 7 |
| RP2350 | 9156 / 11108 / 9932 | 1368 / 1444 / 1384 | 75 / 207 / 139 | 3 / 11 / 5 |

The [dual-core test](../tools/tests/ipc_cores.ino) fills a one-entry
mailbox with a direct post, observes rejection of the next post, then
delivers 64 channel messages to each of two cores and reuses a reader
slot. RP2040 and RP2350 passed at scheduling ratios 1:1, 1:13, 13:1,
1:64 and 64:1. The [shell sketch](../examples/5-systems/45-messages)
passed pause, resume, removal and process exit on all four targets.

### Tiny direct routes

In [54-notify](../examples/6-attiny/54-notify), the source posts two
startup notifications and exits. Both readers received the same static
descriptor. The test samples the stack pointer after each instruction
for 6 ms and checks both output pins and the error pin.

| Target at 8 MHz | Flash B | Static RAM B | Observed stack B | Remaining B | Second output high |
|---|---:|---:|---:|---:|---:|
| ATtiny25 | 1836 | 70 | 28 | 30 | 342 µs |
| ATtiny45 | 1844 | 70 | 28 | 158 | 344 µs |
| ATtiny85 | 1864 | 90 | 28 | 394 | 358 µs |

With both features off, the ATtiny25/45/85 keeper and ATtiny85 port
matched the baseline sizes. The port still ends at its 5120-byte slot
boundary. The shell reserves `sub` and `unsub` even in disabled builds,
so these commands cannot pause a process or disconnect a pipe. That
guard costs 38 flash bytes on both ATmegas in `40-shell`, 96 on RP2040
and 112 on RP2350. Static RAM is unchanged.

Reproduce with `bash tools/test_ipc_messages.sh host avr rp2`.
`tools/test_process_lifecycle.sh avr rp2`, all 33 `tools/test_systems.sh`
checks and `tools/test_loader_memory.sh` also passed. Builds used
avr-gcc 15.3 (ATmegas at 16 MHz), Arm GNU 14.2 and Pico SDK 2.2.0 with
Linux Protosim `7c2732d`. Times and stack usage describe these simulations.
Measure again on hardware with the application's interrupts and load.

## 06 and 08 shared device checks

Run `bash tools/test_peripherals.sh host avr rp2`. C99 and C++11 tests
compare 1024 display bytes, including incomplete last chunks, and check
1, 7, 16 and 128-byte transfers. They also cover missing responses, bad
CRC, calibration, counter wrap, delayed completion, timeout and cancellation.
The [example](i2c.md#sensor-and-display) reports 25.00 °C and 50.00% RH.
Each simulated AVR completes 12 display transactions during conversion.
Both RP2 models complete 72. The full display state takes 45 bytes on AVR
and 64 on RP2, compared with 1024 bytes for just the 128×64 framebuffer.

Each entry gives flash bytes / static RAM bytes / longest observed
`process_run()` in µs. Runs last at least 6500 passes and continue until
the devices finish, with a ceiling of 30000 passes. No physical bus was used.

| Target | Neither | Sensor | Display | Both |
|---|---:|---:|---:|---:|
| ATmega328P | 2826 / 150 / 24 | 3882 / 204 / 140 | 3656 / 226 / 56 | 4666 / 290 / 140 |
| ATmega2560 | 2982 / 150 / 24 | 4038 / 204 / 144 | 3816 / 226 / 56 | 4826 / 290 / 144 |
| RP2040 | 9720 / 1680 / 2 | 11000 / 1732 / 6 | 10588 / 1752 / 5 | 12236 / 1808 / 7 |
| RP2350 | 9084 / 1316 / 2 | 10340 / 1368 / 3 | 9976 / 1388 / 4 | 11536 / 1444 / 5 |

## 09 and 10 streamed input

`bash tools/test_streams.sh host avr rp2` checks each split of the
[field fixtures](records.md#selecting-fields) in C99 and C++11. Cases cover
surrogate pairs, multibyte keys and values, quoting, malformed input,
depth, integer overflow and recovery after a damaged sentence. The
example processes up to four text bytes per turn and replays three
sentences at 2084 µs per byte. It accepts both good frames and reports
the intervening checksum failure. Figures give flash bytes / static RAM
bytes / longest simulated scheduler pass in µs.

| Target | Disabled | KV and CSV | Plus JSON | NMEA alone | All |
|---|---:|---:|---:|---:|---:|
| ATmega328P | 2204 / 116 / 12 | 3334 / 150 / 44 | 4742 / 178 / 80 | 2950 / 155 / 32 | 5492 / 204 / 80 |
| ATmega2560 | 2356 / 116 / 16 | 3484 / 150 / 48 | 4892 / 178 / 84 | 3102 / 155 / 32 | 5642 / 204 / 80 |
| RP2040 | 9064 / 1652 / 2 | 10044 / 1696 / 5 | 12092 / 1712 / 8 | 9664 / 1688 / 3 | 12692 / 1736 / 8 |
| RP2350 | 8476 / 1288 / 2 | 9440 / 1332 / 3 | 11392 / 1348 / 5 | 9064 / 1324 / 3 | 11980 / 1372 / 5 |

## 11b topic delivery

Run `bash tools/test_broker.sh host avr rp2` and
`bash tools/test_ipc_messages.sh host avr rp2`. Host checks include
[topic selection](messages.md#numeric-topics) through the shell, budgets
1, 2 and 8, a broadcast during dispatch, a held loan, late replacement
of a reader and producer and broker cancellation. The example delivers
32 publications as 48 matching deliveries over 128 turns. The baseline
runs the same five clients without messaging. Each entry gives flash
bytes / static RAM bytes / longest observed turn in µs.

| Target | Disabled | Budget 1 | Budget 2 |
|---|---:|---:|---:|
| ATmega328P | 2396 / 209 / 12 | 5482 / 334 / 156 | 5484 / 334 / 220 |
| ATmega2560 | 2548 / 209 / 8 | 5636 / 334 / 160 | 5638 / 334 / 232 |
| RP2040 | 9172 / 1804 / 1 | 12712 / 2004 / 15 | 12760 / 2004 / 21 |
| RP2350 | 8592 / 1440 / 1 | 12088 / 1640 / 10 | 12136 / 1640 / 13 |

## 03a and 03c controller checks

Run `PROTOSIM=../protosim/bin/protosim bash tools/test_bus_pins.sh host avr rp2`
with Protosim v1.0.8 or newer. The C99 and C++11 model combines the
controller and device levels on each line. It checked the combined
write/read, address bytes, read ACK and final NACK, STOP, clock stretching,
arbitration, timeout, cancellation and reuse. Recovery builds handled a
device releasing SDA after three clocks and stopped at nine on a stuck bus.

[14-bus-pins](../examples/2-library/14-bus-pins/14-bus-pins.ino) uses
`BUS_PINS=0` by default, `1` for [GPIO I²C](i2c.md#gpio-controller) and
`2` for [native SPI](spi.md#native-controllers). Sizes are flash / static
RAM in bytes for the board builds. Times are the longest simulated loop
step in µs for disabled / I²C / SPI with `BUS_FIXTURE=1`, excluding UART
reporting. The 4 µs AVR and 1 µs RP2 clocks can round short steps to zero.

| Target | Disabled | I²C | SPI | Maximum step µs |
|---|---|---|---|---|
| ATmega328P | 1072 / 41 | 3690 / 136 | 2834 / 118 | 4 / 44 / 72 |
| ATmega2560 | 1220 / 41 | 3888 / 136 | 2986 / 118 | 4 / 44 / 72 |
| RP2040 | 7900 / 1524 | 10480 / 1624 | 9720 / 1612 | 1 / 2 / 4 |
| RP2350 | 7096 / 1160 | 9704 / 1260 | 8836 / 1248 | 0 / 2 / 3 |

With avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0 all twelve fixture
transcripts matched on Linux and Windows under isolated Wine. GPIO
fixtures expected an address NACK. SPI rejected a 1 Hz maximum, cancelled
a pending byte and then completed eight requests across both selects,
four modes and both bit orders. AVR checked all seven clock choices.
RP2 checked the rate ceiling and received `96 53` in hex through PL022
loopback. Protosim v1.0.7 returned `ff ff` for both RP2 chips.

### 03a and 03c board probes

The sensor example separates its command and read with a conversion
delay. The native SPI example submits one request at a time. Use
[board_bus.ino](../tools/tests/board_bus.ino) for the repeated START and
competing client checks. The default `BOARD_BUS=0` leaves the pins alone.
Modes 1, 2 and 3 select I²C, native SPI and software SPI. Changes are
confined to the test sketches and tools. Existing applications pay no
additional flash or RAM cost.

Run `bash tools/test_board_bus.sh host avr rp2` to build the pin images
and separate model images. Only the latter run in Protosim. The table
gives flash / static RAM in bytes for pin images and the longest
simulated probe step in µs for the three model images, excluding UART.

| Target | I²C | Native SPI | GPIO SPI | Model step µs in the same order |
|---|---|---|---|---|
| ATmega328P | 4476 / 163 | 2872 / 157 | 3064 / 171 | 56 / 56 / 84 |
| ATmega2560 | 4710 / 163 | 3028 / 157 | 3226 / 171 | 56 / 56 / 88 |
| RP2040 | 12800 / 1652 | 10980 / 1664 | 10732 / 1672 | 4 / 3 / 5 |
| RP2350 | 12024 / 1288 | 10160 / 1300 | 9928 / 1308 | 3 / 3 / 3 |

On Protosim v1.0.10 all twelve model reports matched byte for byte
on Linux and Windows under isolated Wine 11.23. The GPIO models use
virtual wires. The AVR native model checks queue completion without
assuming a jumper. The RP2 native model uses internal loopback.
Host tests record the sketch's GPIO transitions and check altered
traces, including missing ACKs, stale data, clock limits and a
cancellation that came too late. Simulated timings cannot establish
which edge a hardware controller reached at cancellation.

**Next gate.** Use the [pin images and recording guide](board-verification.md).
Keep raw UART reports, physical traces and instrument settings together.
Check both register reads with the pin responder and an external device.
Record both SPI drivers with two clients on AVR and RP2.
