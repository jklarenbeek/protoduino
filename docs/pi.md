# Fixed-point PI control

A fan needs more cooling when a temperature stays above its target.
With a target of 128 and a reading of 136, a proportional gain of two
gives a command of 16. The integral term raises that command to 32
over one second of sustained error. When the reading reaches the
target, the proportional part drops to zero and the accumulated
correction remains.

Use [`curve`](../src/mod/curve.h) for a fixed mapping from a reading to a
command. Choose PI when the duration of the error should also matter.
Both stages take one unsigned byte per measurement and return one unsigned
byte per command. The sample and setpoint must use the same scale.

## Standalone control

The [C99 and C++11 header](../src/lib/math/pi_control.h) needs four bytes
of state per controller. It works without pipes, a clock driver or the
scheduler. This example uses a simulated fan with a maximum command of 200.

```c
#include <lib/math/pi_control.h>

static const pi_config_t fan = {128, 32, 128, 0, 200, true};
static pi_state_t state;

uint8_t fan_command(uint8_t reading, uint32_t elapsed_ms)
{
  return pi_step(&state, &fan, reading, elapsed_ms);
}
```

Pass zero for the first interval. For subsequent calls, subtract consecutive
unsigned 32-bit millisecond timestamps. A wrap is fine if the true interval
fits in 32 bits. A zero interval or a gap over 32,767 ms leaves the integral
unchanged and still applies proportional control. The upper bound keeps
worst-case arithmetic within signed 32 bits.

| Field in initializer order | Meaning |
|---|---|
| `setpoint` | Desired reading, from 0 to 255. |
| `kp_q4` | Proportional gain in sixteenths. Use 32 for a gain of two. |
| `ki_q16` | Integral gain in units of 1/65,536 per millisecond. Use 128 for 1/512 per millisecond. |
| `low`, `high` | Inclusive limits on the output. Reversed limits clear the state and return zero. |
| `reverse` | Use `false` for setpoint minus sample, or `true` for sample minus setpoint, as in cooling. |

Zero-initialize each state or call `pi_reset(&state, bias)` to start at a
chosen command when the error is zero. Each step clamps the stored bias to
the current limits. It adds the proportional term, limits that command,
then applies the integral increment for the current error and elapsed time.
Only the part of the increment that fits inside the limits enters the
bias. This prevents windup during saturation. The bias retains fractional
units even when the returned byte rounds down. Set `ki_q16` to zero to
freeze the bias, and reset it if you want to discard earlier corrections.

## Scheduled control

Enable `PROCESS_CONF_PIPELINES=1` for the [optional process](../src/mod/pi.h).
Here the caller has initialized the scheduler and owns a live output pipe.

```cpp
#include <protoduino.h>
#include <mod/pi.h>

PROCESS_INSTANCE(pi, controller);

bool start_fan(ipc_pipe_t *output)
{
  if (!output || !process_new(&process_type_pi, &controller)) return false;
  controller.config = {128, 32, 128, 0, 200, true};
  return process_connect_pipe(&controller.base, output);
}
```

Set the configuration after `process_new()` clears the instance. The first
`process_run()` publishes an input pipe with one usable slot unless a device
already supplied a pipe. Connect a producer with
`process_connect(&source.base, &controller.base)` once that input exists.
The producer should retain any byte that could not be written.

The process handles at most one sample per activation. It peeks at the
input and commits the new bias and consumes the byte only after a successful
output write. A full or disconnected output leaves the sample queued.
Retry on a system interval tick, or call `process_poll(&controller.base)`
after making space or reconnecting in a tickless application. The first
successful retry uses an interval of zero, so time spent blocked adds no
integral error. More queued input requests another poll after success.

By default the process measures **service time** with `millis()` on AVR
and the RP2 [microsecond timer conversion](../src/lib/math/time_units.h)
on Pico boards. Define `PI_CONF_NOW_MS()` before including `mod/pi.h` to
supply another 32-bit millisecond clock. For buffered readings with their
own acquisition timestamps, call `pi_step()` with the original intervals.

## Replay the example

Build [39a-pi](../examples/4-modules/39a-pi/39a-pi.ino) for an Uno, Mega,
RP2040 or RP2350. No sensor or fan is required. The sketch supplies the
recorded times and prints one command per line on UART0 at 9600 baud.

| Sample times in ms | Readings | Expected commands |
|---|---|---|
| 0, 64, 256, 512, 1024 | 136 five times | 016, 017, 020, 024, 032 |
| 2048, 3072 | 255 twice | 200, 200 |
| 4096 | 128 | 016 |
| 4608, 5120, 6144, 7168 | 124, 124, 124, 128 | 004, 000, 000, 008 |

Run `bash tools/test_pi.sh` for the host checks. With Protosim, avr-gcc,
the Arm embedded toolchain and the Pico SDK available, run
`bash tools/test_pi.sh host avr rp2` for the full replay. See the
[campaign results](library-campaign.md#07-evidence-13-december-2026)
for flash, static RAM and scheduling costs. The example gains demonstrate
the arithmetic. Choose gains, limits and a sample rate for your own system.
