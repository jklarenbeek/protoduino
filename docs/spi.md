# Shared SPI bus

Try [38-spi](../examples/4-modules/38-spi/38-spi.ino) without wiring.
Two clients share a software clock. The first sends `SPI ` in mode 0,
most significant bit first. The second exchanges the UTF-8 bytes for
`✓` and a newline in place, in mode 3, least significant bit first.
A loopback connects the data lines in memory. UART0 prints `SPI ✓` once
at 9600 baud, or `?` if a request fails.

## Choose the parts you need

| Header | What it adds |
|---|---|
| [lib/bus/spi.h](../src/lib/bus/spi.h) | Standalone C99 or C++11 queue, device settings, deadlines and cancellation. |
| [lib/bus/spi_soft.h](../src/lib/bus/spi_soft.h) | Optional active-low GPIO driver. Use this or supply a controller callback. |
| [lib/bus/spi_avr.h](../src/lib/bus/spi_avr.h) | Classic AVR master using SPCR, SPSR and SPDR. |
| [lib/bus/spi_rp2.h](../src/lib/bus/spi_rp2.h) | Pico SDK PL022 master on SPI0 or SPI1. |
| [mod/spi.h](../src/mod/spi.h) | Optional process to advance a bus on scheduler ticks. |

These headers need no I²C code, heap, Arduino SPI library or global bus.
Zero-initialize one `spi_bus_t` per controller. Set its `driver` and
`context`. Each outstanding transaction needs its own zero-initialized
request. The following example sends a command and a dummy byte under
one chip select. The second reply byte ends up in `frame[1]`.

```c
#include <lib/bus/spi.h>

static const spi_device_t chip = {100000, 7, 0, false};
static spi_request_t request;
static uint8_t frame[2];

uint8_t read_byte(spi_bus_t *bus, uint8_t command)
{
  if (request.status == ERR_YIELDING) return ERR_IO_BUSY;
  frame[0] = command;
  frame[1] = 0xff;
  request.device = &chip;
  request.tx = request.rx = frame;
  request.length = sizeof(frame);
  request.timeout = 100000;
  return spi_submit(bus, &request);
}
```

The device fields are maximum clock rate in Hz, chip-select identifier,
mode (0–3) and `lsb_first`. The mode holds CPOL in bit 1 and CPHA in
bit 0. Each byte clocks eight bits in both directions. Set `tx = NULL`
to send `fill` on each exchange or `rx = NULL` to discard each reply.
Use disjoint buffers or exactly the same buffer for both directions.
A request can clock 1 to 65,535 bytes. Use smaller requests if other
devices need frequent service and the peripheral permits gaps in selection.

## Service and ownership

Call `spi_step(bus, now)` once per pass through your loop. Each call issues
one command at most. Requests run in submission order. A successful
`spi_submit` means queued. The request's `status` stays `ERR_YIELDING`
through chip-select release. Keep its fields, device and buffers alive
and leave them alone until completion. A failed transfer can leave a
partial reply. Check for `ERR_SUCCESS` before using it.

Use a 32-bit unsigned clock. The timeout uses the same units, starts at
first service and includes release. Service the bus before the clock
wraps a full turn. A deadline aborts the active request on the next step
with `ERR_BUS_TIMEOUT`. Zero rate, invalid mode, zero length or timeout,
missing device, missing driver and two absent buffers give
`ERR_ARG_INVALID`. Resubmission while pending gives `ERR_IO_BUSY`.
Rejected submissions preserve the request.

Call `spi_cancel(&request)` to return the buffers immediately. Cancelling an
active transfer aborts the controller. Cancelling a waiter leaves the pins
alone. Both receive `ERR_PROC_CANCELLED`. Cancelling a finished request
preserves its status. The queue uses links inside the request, so enqueue
and cancellation take constant time. Keep all queue calls on one
cooperative core. Cancel in a client process's `PROCESS_FINALLY()` before
reusing its storage. Release borrowed IPC spans before yielding. A slow
reader can drain the client's completed buffer while the next device runs.

## Use the scheduler

Create a `PROCESS_INSTANCE(spi, worker)`. Set `worker.bus.driver` and
`worker.bus.context` after `process_new(&process_type_spi, &worker)` clears
the instance. Submit to `&worker.bus` and let the worker handle stepping.
It takes one step per [tick](../src/sys/tick.h) and skips the clock read
when idle. `SPI_CONF_NOW()` defaults to `clock_time()` in microseconds.
Time spent paused counts against an active timeout. Destroying the worker
aborts the active client, closes submissions and cancels one waiter per
cleanup turn.

An immediate driver takes one tick to select, one per byte and one to
release. Allow more for readiness polls. Set `TICK_CONF_MILLIS` before
including the tick header. The example uses 1 ms. The default 16 ms tick
requires a longer timeout. For faster service use the standalone loop.

## Use GPIO pins

Set `SPI_EXAMPLE_GPIO=1` in the sketch and connect MOSI to MISO for
loopback. These are software-selected pins. The AVR names are port bits.

| Target | CS A | CS B | SCK | MOSI | MISO |
|---|---|---|---|---|---|
| ATmega328P and ATmega2560 | PB0 | PB1 | PB2 | PB3 | PB4 |
| RP2040 and RP2350 | GP2 | GP3 | GP4 | GP5 | GP6 |

For a custom pin map, set `bus.driver = spi_soft_driver` and point
`bus.context` at a persistent `spi_soft_t`. Supply `sck`, `mosi`, `miso`,
pin `write` and `read` functions, and a wrapping `time_us` clock. Configure
the three output types (selects, SCK and MOSI) with all selects high,
and MISO as an input. Device `cs` values name the select pins.

The software driver rounds a half period up to whole microseconds.
Each poll advances at most one edge. Delayed polls stretch the clock.
Actual timing depends on clock resolution and service frequency. Each
byte needs a start step and 16 edges. At one eligible edge per 1 ms tick
a four-byte request takes 70 ticks including select and release. Use
peripherals that tolerate pauses between edges.

## Native controllers

Use one zero-initialized controller per bus. Give it exclusive ownership
of the registers and a `select(cs, active)` callback. Set all selects
inactive before submitting requests. Both drivers poll for completion on
a later step. The queue retains the request deadline while waiting.
Modes 0–3 and both bit orders are per device. A frequency below the
slowest available clock returns `ERR_ARG_INVALID` without asserting CS.

* On classic AVR set `bus.driver = spi_avr_driver` and point `bus.context`
  at a `spi_avr_t`. Set SS, MOSI and SCK as outputs and MISO as an input.
  Supply the actual `F_CPU`. The [AVR clock divider](https://onlinedocs.microchip.com/oxy/GUID-80B1922D-872B-40C8-A8A5-0CBE009FD908-en-US-3/GUID-C6974F86-9EF8-4215-A97F-0A3924201AB3.html)
  ranges from 2 to 128. Cancellation disables the controller and releases CS.
* On RP2 set `bus.driver = spi_rp2_driver` and point `bus.context` at a
  `spi_rp2_t`. Set `hw` to `spi0_hw` or `spi1_hw` and `peripheral_hz` to
  `clock_get_hz(clk_peri)`. Route the three signals to that SPI function.
  An even prescaler of 2–254 and a second divider of 1–256 keep SCK at
  or below the requested maximum. The driver reverses bytes for LSB
  first. Peripheral reset clears stale FIFO data between clients. Leave
  `internal_loopback` false for an external device. See the
  [RP2040 SPI registers](https://datasheets.raspberrypi.com/rp2040/rp2040-datasheet.pdf).

Build [14-bus-pins](../examples/2-library/14-bus-pins/14-bus-pins.ino)
with `-DBUS_PINS=2` and connect MOSI to MISO on an otherwise unused bus.
The default build leaves these pins idle.

| Target | SCK | MOSI | MISO | Active-low selects |
|---|---|---|---|---|
| ATmega328P | PB5 | PB3 | PB4 | PB2, PB1 |
| ATmega2560 | PB1 | PB2 | PB3 | PB0, PB4 |
| RP2040 and RP2350 | GP2 | GP3 | GP4 | GP1, GP5 |

UART0 at 9600 should report `case status 10 0` and `PASS`. Reserve
`BUS_FIXTURE=1` for simulation. It checks AVR register programming
without assuming a wire and enables internal RP2 loopback in Protosim
v1.0.8 or later. A board capture is still needed for physical timing,
cancellation during an active byte and the first reply after recovery.

The [03c board probe](board-verification.md#03c-spi) uses the same
pin map for native and GPIO drivers. It queues the next client before
cancelling the first. Record all five signals to check the number of
edges before cancellation and decode the first reply independently.

## Supply a controller

The callback receives `(context, device, op, out, in)`. Keep each call
bounded. Never spin on readiness, reenter the queue or retain `in`.

| Operation | Driver contract |
|---|---|
| `SPI_SELECT` | Apply rate, mode and bit order before asserting select. On failure leave the device inactive. |
| `SPI_EXCHANGE` | Send `out` once. Receive one byte even on a write-only request. Store it in `*in` on success. |
| `SPI_RELEASE` | Finish clocking and deassert the current select. |
| `SPI_POLL` | Check the pending command once. A pending exchange gets a fresh `in` pointer. Only the original exchange carries the outgoing byte. |
| `SPI_ABORT` | Deassert select and detach immediately. Discard pending data. The return value is ignored. |

Return `ERR_SUCCESS` when done or `ERR_YIELDING` to request another poll.
On an exchange or release error, the next step issues an abort before
returning the failure to the client.

Run `bash tools/test_spi.sh` for host checks or
`bash tools/test_spi.sh host avr rp2` with Protosim and both toolchains.
See the [campaign results](library-campaign.md#03b-evidence-13-december-2026)
for memory, latency and GPIO measurements.
