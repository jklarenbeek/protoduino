# Buttons and rotary encoders

The [36-button sketch](../examples/4-modules/36-button/36-button.ino)
connects a push button between D2 and ground on an Uno or Mega, or GP2
and ground on a Pico. The sketch enables the pull-up and reads a low pin
as pressed. The onboard LED changes once on press and once on release.
The example assumes an LED on GP25 on RP2.

| What the application needs | Header | State per input |
|---|---|---|
| Press and release | [lib/input/button.h](../src/lib/input/button.h) | `button_t`, 3 bytes on AVR |
| Optional hold and repeat | Same header | `button_timed_t`, 6 bytes on AVR |
| Rotary encoder | [lib/input/quadrature.h](../src/lib/input/quadrature.h) | `quadrature_t`, 2 bytes on AVR |
| A scheduled button source | [mod/button.h](../src/mod/button.h) | One process instance including its button state |

## Sample a button

The standalone headers work in C and C++. Zero-initialize one state per
input. Call the function regularly with a logical level and the current
time. It never waits for a pin to settle.

```c
#include <lib/input/button.h>

static button_t key;

uint8_t sample_key(bool down, uint16_t now_ms)
{
  return button_step(&key, down, now_ms, 10);
}
```

The key starts released. The first changed sample starts a timer. Another
sample at the changed level at least 10 ms later confirms the edge.
Returning to the previous level cancels that timer. The result is
`BUTTON_PRESS`, `BUTTON_RELEASE` or `BUTTON_NONE`. Set the delay to zero
for immediate edges. The current confirmed level is `key.pressed`.

Use the same units for timestamps and intervals. Unsigned subtraction
handles 16-bit clock wrap. Leave enough time to check each deadline before
65,536 units elapse from the start of its timer. Changes between samples
can go unseen, including while a process is paused. Use a clock that
continues advancing during any sleep you want to count.

## Hold and repeat

```c
static button_timed_t menu;

uint8_t sample_menu(bool down, uint16_t now_ms)
{
  return button_timed_step(&menu, down, now_ms, 10, 500, 100);
}
```

This sends `BUTTON_HOLD` 500 ms after the confirmed press, then
`BUTTON_REPEAT` every 100 ms. Either interval can be zero to disable that
event. With hold disabled, repeat starts one repeat interval after the
press. A possible release suppresses both until the pin returns to the
pressed level. A late call delivers at most one event and starts the next
interval from that call. The confirmed level is `menu.key.pressed`.

## Send button events through a pipe

Use the [example](../examples/4-modules/36-button/36-button.ino) for pin
setup, `process_connect()` and the tick loop. Set the following fields
after `process_new()` clears the instance. The optional timing fields need
`BUTTON_CONF_TIMING=1` wherever the process type is used.

```cpp
#define BUTTON_CONF_TIMING 1
#include <protoduino.h>
#include <mod/button.h>

PROCESS_INSTANCE(button, key);

void start_key(bool (*read_key)(void *), void *pin)
{
  process_new(&process_type_button, &key);
  key.read = read_key;
  key.context = pin;
  key.debounce_ms = 10;
  key.hold_ms = 500;
  key.repeat_ms = 100;
}
```

The sketch owns the pin and context. Keep them available until the process
finishes. On each tick the source calls `read(context)` once. Return
`true` for a press and keep the callback short. The sketch uses a 1 ms
tick. The default 16 ms tick can take another 16 ms to confirm a change
after first seeing it. Define `BUTTON_CONF_NOW()` before including the
module to supply a millisecond clock. The defaults use `millis()` on AVR
and `button_ms_from_us(time_us_64())` on RP2.

The source writes at most one binary event byte per tick. The default
layout sends only press and release, so a sink like `blink` can toggle
on each byte. A timed consumer should check the event code.

When the pipe fills, the source keeps sampling. It retries the latest
confirmed level until the reader can catch up. A complete press and
release while blocked can cancel. Hold and repeat events expire on that
tick. Use a sufficiently large pipe if every edge matters. Allow one
sample while disconnected to reset delivery before attaching a new
reader. A button still held at the next connected tick sends a press.

## Decode a rotary encoder

Read both phases together into the low two bits. Initialize with
`quadrature_init(&encoder, ab)`. Each `quadrature_step(&encoder, ab)`
returns +1 for a full `00 → 01 → 11 → 10 → 00` cycle, −1 for the reverse
and zero for a partial cycle. Start at any phase. Reversals cancel
partial movement. Sample fast enough to observe each transition and
feed the original phase pair directly to the decoder.

A two-bit change has ambiguous direction. The decoder discards the
partial count, resumes from the observed phase and sets `encoder.missed`.
Clear the flag after handling it. A whole cycle between samples is
invisible, and a larger jump can look like a valid step.

## Reproduce the checks

Run `bash tools/test_button.sh` for the host tests. Use
`PROTOSIM=../protosim/bin/protosim bash tools/test_button.sh host avr rp2`
with avr-gcc, Arm GNU, `PICO_SDK_PATH` and a Protosim build with RP2350
GPIO support. The [library campaign](library-campaign.md#02-evidence-13-december-2026)
records pin traces, scheduler times and memory costs.
