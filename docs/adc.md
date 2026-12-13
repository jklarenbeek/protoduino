# Sharing the AVR ADC

The [shared ADC sketch](../examples/4-modules/35-shared-adc/35-shared-adc.ino)
reads a potentiometer, toggles an LED at two thresholds and prints the
supply voltage at 115200 baud. On an AVR the two measurements use the
same converter. Other processes can run while its reference settles.

| What the sketch needs | Include | State |
|---|---|---|
| An occasional, synchronous byte sample | [mod/sense.h](../src/mod/sense.h) | `sense_t` |
| A raw, cooperative 10-bit AVR reading, with your own clock | [cpu/avr/adc.h](../src/cpu/avr/adc.h) | One 5-byte `adc_conversion_t` |
| Scheduled measurements from several AVR processes | [sys/adc.h](../src/sys/adc.h), included by the enabled modules | One 7-byte `adc_bus_t` shared by all clients, plus a pointer per client |

## Scheduled measurements

Define `ADC_CONF_ASYNC` before the first Protoduino header. Use the same
setting in every translation unit that uses the process types. Leave
the default of zero for the original process layouts, the small
watchdog-driven sketches and modules started by a shell without a bus.

```cpp
#define ADC_CONF_ASYNC 1
#include <protoduino.h>
#include <mod/sense.h>
#include <mod/vcc.h>

static adc_bus_t converter;
PROCESS_INSTANCE(sense, knob);
PROCESS_INSTANCE(vcc, supply);

void start_sources()
{
  process_new(&process_type_sense, &knob);
  process_new(&process_type_vcc, &supply);
  knob.adc = supply.adc = &converter;
  sense_pin(&knob.sense, 0);
  knob.period = 2;
}
```

Call `start_sources()` after `process_init(NULL)`. Each `process_new()`
clears the new instance, so bind the bus afterwards. Connect the outputs
as in the [example](../examples/4-modules/35-shared-adc/35-shared-adc.ino)
and keep calling `process_run()` and `tick_run()`. A source without a bus
skips the sample. Keep the same bus alive and attached until cleanup ends.

* `sense` sends one byte every `period` ticks if its output has space.
  `sense_pin` scales the input to 0–255. `sense_supply` reports tenths of a
  volt. A channel change during conversion restarts the measurement.
* `vcc` sends text such as `5.0V\r\n` every `VCC_CONF_MILLIS` milliseconds.
  It releases the converter before waiting for its output pipe.
* `SENSE_CONF_SETTLE` and `VCC_CONF_SETTLE` set the reference settling time
  in microseconds, each 1000 by default in cooperative mode. Both modules
  discard the first conversion after selecting the input.

One process owns the hardware at a time. Each step requests another poll
while work remains. The scheduler can deliver a queued event after its poll
pass. This keeps the CPU awake during sampling and needs a running
`micros()` clock. A competing client can take over from a paused owner,
which restarts on resume. Destroying a process only cancels its own
conversion. A disconnected `sense` cancels on its next turn.

Use one bus per physical converter. Keep `analogRead()`, `sense_read()`,
other ADC drivers and ADC interrupt handlers off that converter while
these clients run. The bus coordinates cooperating foreground processes.
It does not synchronize with interrupt handlers or other cores.

## A reading without a process

The AVR header takes a raw ADMUX value and a caller-supplied time in
microseconds. Here a single foreground caller measures the reference
against the supply. Use the returned value only after `adc_step()`
reports completion.

```cpp
#include <cpu/avr/adc.h>

static adc_conversion_t conversion;

void start_sample()
{
  adc_begin(&conversion, ADC_SUPPLY_MUX, micros());
}

bool sample_ready(uint16_t *value)
{
  return adc_step(&conversion, micros(), 1000, value);
}
```

Call `start_sample()` once, then call `sample_ready()` on successive
passes through the loop. Each pass advances at most one phase. Completion
and `adc_cancel(&conversion)` both disable the ADC. The [plain C
probe](../tools/tests/adc_tiny.c) shows the minimum code for a fixed,
already stable input.

## RP2040 and RP2350

The same example uses the existing Pico SDK path on RP2. Select GP26 for
ADC0. The supply reading assumes the Pico's VSYS divider on GP29. The AVR
bus and polling code are excluded. The [GPIO recheck](library-campaign.md#gpio-recheck-13-december-2026)
with Protosim order 08 confirmed both GP25 transitions on both chips.

## Reproduce the measurements

Run `bash tools/test_adc.sh avr` with avr-gcc and Protosim. Add `rp2`
with `PICO_SDK_PATH` and Arm GNU configured. The [library campaign](library-campaign.md)
records the flash, RAM, sample times and scheduler measurements.
