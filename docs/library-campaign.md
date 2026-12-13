# Protoduino library campaign

## Router

Work alongside the [optimization campaign](optimization-campaign.md).
The next library order is **02**. Share any Protosim prerequisites with
its companion campaign. The [generated UTF-8 matcher](optimization-campaign.md#generated-dfa-and-interrupt-polls)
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
| 02 | None | Ready | Debounce buttons using timestamped levels. Make hold, repeat and quadrature decoding optional. Replay bounce, wraparound, simultaneous inputs and missed transitions. Check the standalone cost on ATtiny. |
| 03 | Optimization 05–06 | Ready | Start with nonblocking I²C transactions on a shared controller. Add SPI independently. Test timeouts, missing devices, repeated starts, contention and cancellation with a fake bus, then a board. |
| 04 | Optimization 01, 03–06 | Ready | Extract bounded record parsing from the UTF-8 regex pipe. Test CRLF, four-byte characters split across a ring, oversized input and recovery. Keep binary framing and CRC optional. |
| 05 | Protosim 05 | Ready | Extend `sys/settings.h` with optional recoverable writes. Interrupt each write step. On reboot accept only the complete old or new record. Preserve the existing EEPROM format by default. |
| 06 | 03 | Open | Read an environmental sensor without holding the bus during conversion. Check calibration and recovery after a missing response. |
| 07 | 01 | Ready | Add fixed-point control beside `smooth`, `limit` and `curve`. Check saturation, integral windup and variable sample intervals against reference traces. |
| 08 | 03 | Open | Drive a small display in bounded transfers. Compare page output and required RAM with a full framebuffer and exercise a delayed display. |
| 09 | 04 | Open | Parse selected fields from streamed key-value, CSV and JSON input. Check escaping, split UTF-8, numeric overflow and configurable depth. |
| 10 | 04 | Open | Start with one selectable serial protocol. Replay valid and damaged NMEA sentences or Modbus RTU frames with realistic timing and verify recovery. |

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
Tools were avr-gcc 15.3, Arm GNU 14.2 and Pico SDK 2.2.0. No physical
board or native Windows installation was tested.
