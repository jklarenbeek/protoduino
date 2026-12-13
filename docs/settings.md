# Recoverable AVR settings

Use [44-settings](../examples/5-systems/44-settings/44-settings.ino) to change
an Uno or Mega LED pattern without rebuilding. The sketch reserves EEPROM
bytes 32 through 43. It restores the last complete pattern on startup.
The port runs on UART0 at 9600 baud.

```sh
bash tools/build_sketch.sh atmega328p 16000000 examples/5-systems/44-settings/44-settings.ino
elf=tools/out/44-settings-atmega328p.elf
node tools/port.mjs "$elf" --sim "../protosim/bin/protosim $elf -m atmega328p --warp" \
    settings "set on 8" "set off 42" power settings
```

On a board, use `--port /dev/ttyACM0` in place of `--sim` and its argument.
Omit `power` and cycle the board manually. Keep the matching ELF for the
names, defaults and port description. Each `set` is one transaction.
Use `settings_save()` to change several values as a single transaction.

## Choose a layout

Define settings once in the sketch, before including `mod/port.h`.
The port is optional. Reading or saving settings from firmware works
without a serial device or scheduler.

```cpp
#define SETTINGS(X) \
  X(on,      10, "LED on time in 10 ms units") \
  X(off,     90, "LED off time in 10 ms units") \
  X(enabled,  1, "zero stops the LED")
#define SETTINGS_CONF_RECOVERABLE 1
#define SETTINGS_CONF_AT 32
#include <sys/settings.h>
```

| Configuration | EEPROM bytes for N settings | Behavior |
|---|---:|---|
| Default, `SETTINGS_CONF_RECOVERABLE=0` | N + 1 | Original values and trailing mark. An interrupted update can mix old and new bytes. |
| `SETTINGS_CONF_RECOVERABLE=1` | 2 × (N + 3) | Keep the last complete copy until the other slot commits. Use built-in defaults if neither slot is valid. |

`SETTINGS_CONF_AT` defaults to 0. Reserve `SETTINGS_EEPROM_BYTES` starting
there. Recovery supports 1 to 255 settings and checks the end of EEPROM
at compile time. Check other EEPROM users yourself. For example, the
six settings of `51-keeper` take 18 bytes with recovery enabled. Its
two slots start at 32 to leave counters 16 through 18 alone.

The layouts have no automatic migration. Before changing layout or
reordering settings, record the old values with the old ELF. Choose a
fresh erased range for the new layout, then restore the values by name
using the new firmware and ELF. The CRC excludes field names.
This implementation uses AVR EEPROM. RP2 flash storage needs a separate
erase and commit strategy.

## Read and write in a sketch

`setting(SETTING_on)` returns one byte. For multiple values in one
scheduler turn, check the records just once. Use a valid setting index.
Let the snapshot expire before yielding or writing to EEPROM.

```cpp
uint16_t slot = settings_active();
uint8_t on = settings_value(slot, SETTING_on);
uint8_t off = settings_value(slot, SETTING_off);
```

With recovery enabled, keep a writer and any source array alive between
turns. This example starts a save on request and advances it once per call.

```cpp
static settings_writer_t writer;
static const uint8_t pattern[SETTINGS_COUNT] = {8, 42, 1};
static bool saving;

bool start_pattern(void)
{
  if (saving || !settings_save(&writer, pattern)) return false;
  saving = true;
  return true;
}

void service_pattern(void)
{
  if (saving && settings_step(&writer)) {
    saving = false;
    if (settings_apply) settings_apply();
  }
}
```

- A successful `settings_save` borrows exactly N RAM bytes. Keep them
  unchanged through completion or cancellation. For one field, use
  `settings_change(&writer, SETTING_on, 8)`. It reads the other values
  from the previous copy or defaults as needed.
- Start returns false when busy or given an invalid argument. Only
  advance a writer that started successfully. A step issues at most one
  byte update. Retry on later turns until the final byte has finished
  programming and the step returns true. No background task is required.
- `settings_cancel(&writer)` releases the source and ownership. An
  already issued commit can still finish. Cancel during process cleanup
  before reclaiming the writer. Retry a subsequent start once EEPROM is ready.
- Use one translation unit for settings and the port. The reservation
  coordinates cooperative callers. Keep EEPROM operations out of ISRs.
  AVR reads may wait for a pending write. In latency-sensitive code
  read at startup and after completion, then work with the applied values.
  Selecting a slot at the start of a save or read scans up to two records.
  Measure the actual setting count on your board.

## Port and recovery rules

The [level 1 port](loader.md#settings) reads a snapshot with `s` and
holds it through the reply. Level 2 accepts `S` to change one index
and acknowledges only after the commit finishes. It refuses raw EEPROM
writes to the two slots. A busy reply means another operation needs to
finish first. The current [host tool](../tools/port.mjs) recognizes the
`settings2` ELF note and calls `settings_apply()` after the acknowledgement.
A sketch that caches values should also call it at startup.

Each slot holds a commit byte, an 8-bit generation, N values and CRC-8
(polynomial 0x07, initial value N) over the generation and values.
The writer invalidates the older slot before changing it, then writes
the generation, values and CRC before publishing 0xA5. If both copies
validate, their generations differ by one modulo 256. The recovery
test assumes power loss can damage the byte being programmed while
the other bytes remain intact. CRC-8 cannot detect every possible
multi-byte corruption. Repeated saves also consume EEPROM write cycles.

Run `bash tools/test_settings.sh host avr` for the
[interruption and timing checks](library-campaign.md#05-evidence-13-december-2026).
