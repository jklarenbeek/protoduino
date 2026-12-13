# Shared I²C transactions

The [37-i2c sketch](../examples/4-modules/37-i2c/37-i2c.ino) writes
`24°C` and a newline to a simulated register device. A second request
selects register zero, issues a repeated START and reads those six bytes
into the reply buffer. UART0 prints the reply at 9600 baud. The controller
in the sketch runs entirely in memory. Use the optional [GPIO controller](#gpio-controller)
for an external device.

## Use the standalone C or C++ interface

Include [lib/bus/i2c.h](../src/lib/bus/i2c.h). Zero-initialize one bus per
controller and one request per outstanding transaction. Set `bus.driver`
and, if needed, `bus.context`. This example queues a two-byte register
read on an already configured bus.

```c
#include <lib/bus/i2c.h>

static i2c_request_t sample;
static const uint8_t reg = 3;
static uint8_t data[2];

uint8_t read_sample(i2c_bus_t *bus)
{
  if (sample.status == ERR_YIELDING) return ERR_IO_BUSY;
  sample.address = 0x48;
  sample.tx = &reg;
  sample.tx_len = 1;
  sample.rx = data;
  sample.rx_len = sizeof(data);
  sample.timeout = 20000;
  return i2c_submit(bus, &sample);
}
```

Call `i2c_step(bus, now_us)` once per pass through your loop. Each call
issues at most one command or checks a command already in progress.
Choose any unsigned 32-bit clock and give `timeout` in the same units.
The example uses microseconds. The budget starts at the first START
attempt and includes STOP. Queued requests have yet to start their
clocks. Service an active request before the counter makes a full lap.

Use an unshifted seven-bit address. Each direction accepts 0 to 255 bytes.
Set one length to zero for a pure read or write. The bus rejects two
zero lengths, missing buffers, invalid addresses and zero timeouts with
`ERR_ARG_INVALID`. A second submission of a pending request returns
`ERR_IO_BUSY`. Both errors leave the request unchanged.

## Keep ownership explicit

`i2c_submit` returns `ERR_SUCCESS` when the request joins the queue.
Its `status` stays `ERR_YIELDING` until completion. Keep the request and
both buffers alive and unchanged during that time. A combined transaction
can reuse the same storage for its write and read. The driver consumes
all write bytes before the first read. Use the reply only on
`ERR_SUCCESS`. A failed read can leave a partial result.

The queue uses links inside the requests. It serves clients in submission
order without allocating or copying payloads. Each submission, step and
cancellation takes constant work, subject to the driver contract below.
Keep all calls on one cooperative scheduler core. An interrupt handler
can signal readiness separately. Never let it modify the queue.

Call `i2c_cancel(&sample)` to return the buffers immediately. Cancelling
an active request issues one abort. Cancelling a waiter leaves the
controller alone. Both report `ERR_PROC_CANCELLED`. Cancelling a finished
request preserves its result. If the owner is a process, cancel its
request in `PROCESS_FINALLY()` before reusing process storage.

## Let the scheduler advance the bus

Include [mod/i2c.h](../src/mod/i2c.h) and start one `i2c` process per
controller. Set `worker.bus.driver` and `worker.bus.context` after
`process_new()` clears the instance. Submit to `&worker.bus` and let
the process handle all calls to `i2c_step`. The process needs the
[tick](../src/sys/tick.h). With an empty queue it skips the clock read.
Define `I2C_CONF_NOW()` before including the module to supply your own
clock. The default is `clock_time()` in microseconds.

Allow one tick per address, data byte, STOP and extra readiness check.
With a 1 ms tick a one-byte register selection and a two-byte read take
six ticks when every command completes immediately. The default 16 ms
tick needs a larger timeout. For faster service call the standalone
interface from a more frequent loop. Pausing the worker suspends service
until the next tick after resume. Time spent paused counts against an
active request. Destroying the worker aborts the active request and
releases one queued request per cleanup turn.

A slow reader can drain a completed reply a byte at a time while the
controller serves another client. Keep the reply in caller-owned storage.
Release any borrowed IPC span before yielding. The
[process test](../tools/tests/i2c_process.c) sends a four-byte UTF-8
character through a pipe with one usable slot.

## GPIO controller

Include [i2c_soft.h](../src/lib/bus/i2c_soft.h) for single-controller
open-drain I²C. Set `bus.driver = i2c_soft_driver` and point `bus.context`
at a zeroed `i2c_soft_t`. Give it distinct `scl` and `sda` identifiers and
external pull-ups to a compatible supply. Set the output latches low
before changing pin direction. Implement `low(pin, true)` by driving low
and `low(pin, false)` by switching to high impedance. The `read` callback
samples the actual pin level.

Supply a wrapping microsecond counter in `time_us` and set `half_us` to
at least 5. Call `i2c_step` often. Each step advances at most one clock
edge. Slow polling stretches the transaction, so size the timeout for
your actual loop rate. The driver waits for released SCL across calls,
reports a lost high data bit as `ERR_BUS_ARBITRATION` and releases both
lines on cancellation. Define `I2C_SOFT_CONF_CLEAR=1` consistently across
the build to attempt up to nine recovery clocks on stuck SDA before a
START. This defaults off. See the [NXP bus clear procedure](https://community.nxp.com/pwmxy87654/attachments/pwmxy87654/Power-Management/1156/1/UM10204.pdf#page=20).

Build [14-bus-pins](../examples/2-library/14-bus-pins/14-bus-pins.ino)
with `-DBUS_PINS=1` for an SHT3x at address `0x44`. SCL/SDA use PB0/PB1
on ATmega328P and ATmega2560, or GP2/GP3 on RP2040 and RP2350. UART0 at
9600 reports hundredths of °C and percent RH. The default build leaves
the bus pins alone. Reserve `BUS_FIXTURE=1` for simulation, where the
test samples direction bits and expects an address NACK. Electrical
timing and sensor measurements require a board.

For combined register transactions, use the separate
[03a board probe](board-verification.md#03a-register-reads-and-recovery). A second pair of
open-drain pins can provide known replies or just hold the lines for
the recovery and timeout tests. The checker reads the UART result
and a two-channel digital CSV export from the same run.

## Supply a driver

The callback receives `(context, op, out, in)`. Keep it bounded. Never
wait in a loop, call back into the queue or retain a client pointer.

| Command | Driver action |
|---|---|
| `I2C_START_WRITE`, `I2C_START_READ` | Send START and address `out` in the requested direction. |
| `I2C_WRITE` | Write one byte from `out`. |
| `I2C_RESTART_READ` | Switch to reading address `out` with a repeated START and no intervening STOP. |
| `I2C_READ_ACK`, `I2C_READ_NACK` | Receive one byte and ACK it, or NACK the last byte. Store it in `*in` only on success. |
| `I2C_STOP` | Finish the transfer and release the controller. |
| `I2C_POLL` | Check the pending command once. A pending read receives its destination again. |
| `I2C_ABORT` | Detach immediately on timeout or cancellation. The return value is ignored. Handle any remaining hardware recovery internally before starting another transaction. |

Return `ERR_SUCCESS` for completion or `ERR_YIELDING` to request a poll.
The bus never reissues a pending command. A device `ERR_BUS_NACK` asks
the bus to send STOP before releasing the request. A failed STOP reports
its own error. For other failures the driver must already have released
the controller. Return `ERR_BUS_ARBITRATION` after lost arbitration
without sending STOP. Timeout triggers an abort and reports
`ERR_BUS_TIMEOUT`.

Run `bash tools/test_i2c.sh` for the host checks or
`bash tools/test_i2c.sh host avr rp2` with the cross compilers and
Protosim. The [campaign measurements](library-campaign.md#03-evidence-13-december-2026)
include simulated scheduler latency, flash and static RAM.

## Sensor and display

[47-environment](../examples/5-systems/47-environment/47-environment.ino)
uses a simulated controller. Its first frame runs alongside a measurement.
The second displays the measured humidity as a bar. Set `ENV_SENSOR=0`
or `ENV_DISPLAY=0` to build either part independently. A real setup needs
a controller driver, a powered sensor and a panel-specific reset and power
sequence. Both headers work without the scheduler.

* Zero-initialize `sht3x_t` from `lib/bus/sht3x.h`. Call
  `sht3x_begin(&sensor, &bus, 0x44, 50000)` once and pass microseconds to
  `sht3x_step(&sensor, now)`. The bus is free between the measurement
  command and the read. The default `SHT3X_CONF_CONVERSION_US` is 16000
  for high repeatability at 2.4–5.5 V. Choose a delay for the actual supply.
  Both CRCs must pass before `temperature` and `humidity` change. They use
  hundredths of °C and percent RH. Optional offsets in the same units
  compile out with `SHT3X_CONF_CALIBRATION=0`. See the
  [SHT3x-DIS timing, commands and conversion formulas](https://sensirion.com/media/documents/213E6A3B/63A5A569/Datasheet_SHT3x_DIS.pdf).
* Zero-initialize `ssd1306_t` from `lib/bus/ssd1306.h`. Call
  `ssd1306_begin(&display, &bus, 0x3c, 128, 8, 50000, render, context)`
  and advance with `ssd1306_step(&display)`. Width is 1–128 columns,
  height 1–8 eight-pixel pages. Fill the supplied output bytes, one per
  column, with bit zero at the top. `SSD1306_CONF_CHUNK` defaults to 16.
  Keep the renderer context valid throughout the frame and reserve this
  panel for a single writer. See the [SSD1306 page addressing commands](https://www.olimex.com/Products/Modules/LCD/MOD-OLED-128x64/resources/SSD1306.pdf#page=37).
* Each begin returns `ERR_SUCCESS` when queued. Call `i2c_step` once per
  turn and advance each active client until it returns a status other
  than `ERR_YIELDING`. Retry after a terminal error with a fresh begin.
  Use `sht3x_cancel` or `ssd1306_cancel` before releasing an active client.
