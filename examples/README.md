# The examples, in order

The examples are a course. Each track builds on the one before it, and inside a
track each sketch adds one idea. The Arduino IDE shows the tracks as submenus of
**File > Examples > protoduino**.

Every sketch starts with a comment that says what it demonstrates. The sketches
of tracks 4 and 5 talk at 115200 baud unless their comment says otherwise.

## Circuit lessons

Each of the 53 sketches has a sibling `<sketch>.circuit.json`. Build
[Protosim](https://github.com/jklarenbeek/protosim/blob/main/documents/circuits.md)
1.0.19 or later with `make GUI=1`. The two programs run locally. Neither
needs a physical board.

From the Protoduino checkout, try a sunrise on an Uno.

```sh
python3 tools/circuit_examples.py --build 35-shared-adc
../protosim/bin/protosim-circuit \
  examples/4-modules/35-shared-adc/35-shared-adc.circuit.json \
  tools/out/35-shared-adc-atmega328p.elf
```

The square wave charges a capacitor. The sketch reads the voltage on A0
and toggles the porch light on PB5 as it crosses two thresholds. Press
Space to freeze the traces. Move along the plot to compare the two
voltages at the same instant. Try doubling the capacitance on a copy
of the circuit and running it again.

| Track | Experiment |
| --- | --- |
| 1 · Protothreads | Use F2 in 09 to follow items 0 through 31 through the bounded buffer. |
| 2 · Library | In 14, compare the two active-low chip selects. An SPI loopback returns each byte. |
| 3 · Processes | In 22-process-serial, connect and try lowercase input. Which bits change? |
| 4 · Modules | Send a globe and a line feed to 39-records. One character costs four UTF-8 bytes. |
| 5 · Systems | In 45, read the two subscriptions and find the same temperature at both readers. |
| 6 · ATtiny | Change Heat in 53 to 1, 2.5 and 4.5 V. Compare the sampled duty on PB4. |
| 7 · Text UI | In 21, use F2, Connect and then type `sram` and Enter at the command line. |
| 8 · Multicore | Use 60 to stop the blinker on core 1 from the shell on core 0. |

**F2** switches between the schematic and the built-in serial terminal.
**Connect** restarts the simulated firmware for live input. Wait for the
prompt on the half-duplex ATtiny85. Examples 50 and 52 speak a binary
protocol. Their supplied request reads port status. Inspect the hex and
bit display above the circuit. For a full host session use
[the port client](../tools/port.mjs).

A TX bit is a virtual latch driven by a bit of each UART0 output byte.
The latch feeds a simulated load so a serial-only sketch also has a
circuit to investigate. Its lamps do not represent extra board pins.
The clock, lamps and RC parts are simulator components. The MCU reads
and writes only the bindings named in the document. On ATtiny25/45/85,
Protosim reconstructs the synchronous 8-bit OC1B signal from Timer1 and
the compare register for this exercise. Treat duty as a sampled estimate.

### Building and checking

Run `python3 tools/circuit_examples.py` to check coverage without a
compiler. Use `--build` with sketch folder names to build a selection
or without names for the full course. It writes the normal
`tools/out/<sketch>-<target>.elf` files. Profiles in
`extensions.protoduino` select one of three known build paths.

* AVR uses the [standalone builder](../tools/build_sketch.sh) with
  avr-gcc, avr-libc and the listed defines. Mega and Uno use 16 MHz,
  ATtiny85 uses 8 MHz.
* 09 and 13 exercise the Arduino Uno core with `arduino-cli` and the
  installed `arduino:avr` platform. 09 also builds with the standalone core.
* 60 and 61 use [the RP2 builder](../tools/build_rp2.sh), CMake,
  arm-none-eabi-gcc and `PICO_SDK_PATH` pointing to the Pico SDK.
  These target RP2040 and RP2350 Arm respectively.

A sketch may support other targets. The circuit selects one tested
configuration, including the pin mapping and supply. No circuit metadata
or desktop logic is linked into a sketch.

After building all sketches, run the following command for one JSON
result per example. Use a new directory for the recordings. Leave out
`--record` for temporary traces or replace `--run` with `--check` to
validate just the documents.

```sh
python3 ../protosim/scripts/circuit-examples.py --protoduino . --run --record /tmp/lesson-recordings
```

## 1 Protothreads

How a stackless thread works, without a scheduler: one function that returns
where it waits and continues there on the next call. These are plain sketches;
nothing in them is a module.

| Sketch | What it adds |
|--------|--------------|
| `01-pt-wait-one-basic` | Three threads that take turns: `PT_BEGIN`, `PT_WAIT_ONE`, `PT_END`. |
| `02-pt-wait-one-block` | What happens when a thread ends or exits: in v2 it stays ended until it is reset. |
| `03-pt-wait-until-while` | `PT_WAIT_UNTIL` and `PT_WAIT_WHILE`: waiting for a condition. |
| `04-pt-finally-basic` | `PT_FINALLY`: the code that runs when a thread ends, whatever ended it. |
| `05-pt-finally-extended` | The same with several threads and every way out. |
| `06-pt-catch-basic` | `PT_RAISE`, `PT_CATCH`, `PT_CATCHANY`: errors without a stack. |
| `07-pt-yield-basic` | `PT_YIELD`: a thread that hands out values. |
| `08-pt-yield-foreach` | `PT_FOREACH`: a thread that consumes them, also nested. |
| `09-pt-sem-buffer` | Semaphores: a bounded buffer between a producer and a consumer. |
| `10-pt-wait-for-timer` | Time: a thread that waits for a timer. |

## 2 Library

The pieces under the scheduler, each on its own.

| Sketch | What it adds |
|--------|--------------|
| `11-lib-ringb8-basic` | The ring buffer the serial drivers are built on. |
| `12-sys-uart-echo` | The UART driver and the ring buffer: an echo. |
| `13-pt-basic-echo` | A protothread that echoes keys, decoded by the ANSI parser. |
| [`14-bus-pins`](2-library/14-bus-pins) | Leave bus pins idle by default. Choose `BUS_PINS=1` for [GPIO I²C](../docs/i2c.md#gpio-controller) or `BUS_PINS=2` for [hardware SPI loopback](../docs/spi.md#native-controllers). |

## 3 Processes

A process is a protothread the scheduler knows: it has a name, a priority,
events and pipes.

| Sketch | What it adds |
|--------|--------------|
| `20-process-basic` | `PROCESS_DEFINE`, `PROCESS_THREAD`, `process_run`: processes and events. |
| `22-process-serial` | The serial line as a device process, read and written through pipes. Written for the ATmega2560 at 9600 baud. |

## 4 Modules

A module is a process type in a header of its own (`src/mod/`). It reads its
input, writes its output and knows nothing about who is at the other end. The
sketch decides what is connected to what.

| Sketch | What it adds |
|--------|--------------|
| `30-ticker-blink` | Two modules and one pipe: `ticker \| blink`. `process_connect()`, the tick. |
| `31-filter` | A filter between a device and itself: `serial:0 \| upper \| serial:0`. |
| `32-sensor` | A source that measures: `vcc \| serial:0`. No part and no pin needed. |
| `33-your-own-module` | Writing one: the five rules of a module, in a sketch. |
| [`34-regex`](4-modules/34-regex) | Validate UTF-8 serial records on a pipe, optionally on the second RP core. Select a [generated DFA](../docs/regex.md#fixed-records-with-a-generated-dfa) with `-DREGEX_CONF_ENABLED=1 -DREGEX_CONF_DFA=1`. |
| [`35-shared-adc`](4-modules/35-shared-adc) | Use a potentiometer and a supply monitor together. Two AVR processes [share the ADC](../docs/adc.md) while other processes run. |
| [`36-button`](4-modules/36-button) | Connect a push button to ground on D2 or GP2. The LED follows [debounced presses and releases](../docs/buttons.md) while other processes run. |
| [`37-i2c`](4-modules/37-i2c) | Write and read a simulated [I²C register device](../docs/i2c.md) with two queued requests. UART0 prints `24°C` at 9600 baud. No wiring required. |
| [`38-spi`](4-modules/38-spi) | Share a [software SPI bus](../docs/spi.md) between two devices. UART0 prints `SPI ✓` at 9600 baud. Use the built-in loopback or connect MOSI to MISO with `SPI_EXAMPLE_GPIO=1`. |
| [`39-records`](4-modules/39-records) | Count [UTF-8 record](../docs/records.md) bytes in place. Send LF or CRLF lines to UART0 at 9600 baud. Get a count from `0` to `8`, `!` for malformed input or `+` for overflow. |
| [`39a-pi`](4-modules/39a-pi) | Replay a [fixed-point PI controller](../docs/pi.md) with irregular sample times and a saturated fan command. UART0 prints 12 commands at 9600 baud. No wiring required. |

## 5 Systems

Modules, a command line and, where the part allows it, a way to add modules
while the system runs.

| Sketch | Part | What it adds |
|--------|------|--------------|
| `40-shell` | ATmega328P, ATmega2560 | A shell: list processes and modules, start, pause, end and connect them, read the log. |
| `41-shell-tiny85` | ATtiny85 | The same shell in 8 KB, on a serial line made of two pins. |
| `42-shell-loader` | ATmega328P, ATmega2560 | Flash slots: `get` receives a module that was not part of the sketch, `del` removes it. Needs a bootloader that programs pages for the running system. |
| `43-monitor` | ATmega328P, ATmega2560 | A finished system: modules chosen and connected by the sketch, and a shell that can only look. |
| [`44-settings`](5-systems/44-settings) | ATmega328P, ATmega2560 | Change the LED pattern with `tools/port.mjs` at 9600 baud. [Recoverable settings](../docs/settings.md) keep a complete pattern across interrupted saves. |
| [`45-messages`](5-systems/45-messages) | ATmega328P, ATmega2560, RP2040, RP2350 | Connect two subscribers to a temperature source, pause one and resume it. See [message options and build flags](../docs/messages.md). |
| [`46-shell-lab`](5-systems/46-shell-lab) | ATmega328P, ATmega2560, RP2040, RP2350 | Try [named pipelines](../docs/shell-campaign.md), live configuration, scripts, editing and AVR presets. |
| [`47-environment`](5-systems/47-environment) | ATmega328P, ATmega2560, RP2040, RP2350 | Run a simulated SHT3x and SSD1306 on the [same I²C bus](../docs/i2c.md#sensor-and-display). |
| [`48-streams`](5-systems/48-streams) | ATmega328P, ATmega2560, RP2040, RP2350 | [Select fields](../docs/records.md#selecting-fields) from key-value, CSV and JSON records. Replay timed NMEA sentences. |
| [`49-topics`](5-systems/49-topics) | ATmega328P, ATmega2560, RP2040, RP2350 | [Route numeric topics](../docs/messages.md#numeric-topics) from two publishers to three subscribers. |

`docs/loader.md` is the manual for this track: modules, the shell, flash slots,
the bootloader and the tools.

## 6 ATtiny

The same framework on the smallest parts, put together differently. An
ATtiny85 has room for the shell of track 5, as `41-shell-tiny85` shows, but
not for much beside it. Here the shell moves to the PC and the part keeps a
port: a process that reads memory, writes memory and calls a function when
asked. What is left is room for work.

| Sketch | Part | What it adds |
|--------|------|--------------|
| `50-port` | ATtiny85, 45 | The port, and `tools/port.mjs`, the shell on the PC: `ps`, `mods`, `ipc`, `stop`, `join`, `run`, `write` as in example 40, open after a press of the reset button. On the ATtiny85 also `get` and `del`: modules into two flash slots while it runs. The watchdog as the tick, and sleep while idle. |
| `51-keeper` | ATtiny85, 45, 25 | A chip that looks after a bigger board: resets it when its heartbeat stops, holds it in reset while the supply is low, resets it on request, and counts what it did in EEPROM. |
| `52-sentinel` | ATtiny85, 45, 25 | Asleep nearly always: wakes on its watchdog, measures the temperature of the chip and its supply, keeps the last samples and the extremes in EEPROM. |
| `53-regulator` | ATtiny85, 45, 25 | `sense \| smooth \| curve \| pwm`: a signal in, a smooth answer out. A fan that follows a temperature, as built. |
| [`54-notify`](6-attiny/54-notify) | ATtiny85, 45, 25 | Send a startup message to two output processes using [direct routes](../docs/messages.md#direct-routes). |

The keeper, sentinel and regulator have three things in common.

- **A byte is a sample.** The modules for signals (`sense`, `pulse`,
  `smooth`, `limit`, `curve`, `pwm`, `record`) pass numbers from 0 to 255,
  not text.
- **Settings.** What an appliance runs on is a list of named bytes
  (`sys/settings.h`): built in, and changeable on the finished chip from the
  PC, where the changed values are kept in EEPROM.
- **The RAM of the part decides how it is put together.** On an ATtiny85
  every stage is a process with a pipe to the next and the port is there. On
  an ATtiny45 the stages are functions of one process, with the port. On an
  ATtiny25 they are functions of one process and there is no port. It is the
  same module code each time, and the sketch chooses.

`docs/loader.md` has the details and the figures.

## 7 Text UI

Terminal output and input, independent of tracks 4 to 6.

| Sketch | What it adds |
|--------|--------------|
| `21-process-mcurses` | A dashboard and a line editor share one VT screen. Type `sram` to see the current heap gap. |
| [`22-tui-render`](7-text-ui/22-tui-render/22-tui-render.ino) | The default layout fits an Uno. Try [buffered rendering](../docs/tui.md#76-optional-screen-diffs) on a Mega, RP2040 or RP2350. |
| `23-ansi-parser` | Reading escape sequences: the parser. |
| `24-ansi-keys` | Keys: arrows, function keys, modifiers. |
| `25-tui-robust` | The layout engine against hostile input. |
| `26-rune-conformance` | The Unicode tables, checked on the part. |
| [`27-regex`](7-text-ui/27-regex) | Run a flash pattern, feed one byte at a time and optionally compile in RAM. Build with `-DREGEX_CONF_ENABLED=1`. |
| [`28-regex-backtrack`](7-text-ui/28-regex-backtrack) | Compare two UTF-8 fields with `\1`. Build with `-DREGEX_CONF_ENABLED=1 -DREGEX_CONF_BACKTRACK=1`. |
| [`29-tui-canvas`](7-text-ui/29-tui-canvas) | [Draw cells, scroll and locate a mouse click](../docs/tui.md#editable-cells-and-pointer-input) on a 10×3 grid. |

## Building outside the Arduino IDE

- **protosim.** `tools/build_sketch.sh <mcu> <f_cpu> <sketch.ino>` builds a
  sketch with avr-gcc alone and writes `tools/out/<sketch>-<mcu>.elf`, which
  protosim runs. `tools/talk.mjs --sim "<protosim> <file.elf> -m <mcu>" ps mods`
  then holds a conversation with a shell. `tools/test_systems.sh` checks
  the shell, loader and ATtiny appliances. Run
  `bash tools/test_ipc_messages.sh host avr` for `45-messages` and
  `54-notify`. Add `rp2` for the RP2040 and RP2350 shell and cross-core tests.
- **PlatformIO.** The repository is an Arduino library with a
  `library.properties`, so `pio ci --lib . --board uno examples/4-modules/30-ticker-blink`
  builds an example against it. This has not been run for this revision: the
  PlatformIO registry was not reachable where it was written.
- **ATtiny.** No ATtiny core is needed for `41-shell-tiny85` and track 6 when
  they are built with `tools/build_sketch.sh attiny85 8000000 ...` (or
  `attiny45`, `attiny25`). In the Arduino IDE they need an ATtiny core such as
  ATTinyCore; that has not been tried. protosim runs them with
  `-m attiny85 -f 8000000 --soft-uart B0,B1,9600`, which puts their serial
  line of two pins on its pseudo terminal. The `54-notify` example uses
  PB0 and PB1 for its two outputs instead. The test watches both pins and
  checks that the error pin PB2 stays low.
