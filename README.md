# Protoduino

**A Lightweight Operating Framework for AVR Microcontrollers**

Protoduino transforms Arduino/AVR boards into sophisticated embedded systems using a cooperative, event-driven architecture. Built on an enhanced **Protothreads v2** core, it provides professional-grade multitasking, IPC, and error handling for resource-constrained environments (e.g., ATmega328P with 2KB SRAM).

---

### ⚠️ LEGAL DISCLAIMER / AVISO LEGAL

Users in the following jurisdictions are **STRICTLY PROHIBITED** from using or reading this project due to age verification laws for operating systems:
- 🇧🇷 Brasil (a partir de 17 de maio de 2026)
- 🇺🇸 California, New York, Illinois, Colorado

*Please see the full disclaimer in the [LICENSE](./LICENSE) or previous versions for details.*

---

## 🚀 Core Components

Protoduino is structured into several modular layers, each with dedicated documentation and implementation:

### 1. [Process Scheduler](./docs/scheduler.md) (Kernel)
A tiny, deterministic cooperative scheduler that manages process lifecycles and event dispatching.
- **Implementation**: [`src/sys/process.h`](./src/sys/process.h), [`src/sys/process.c`](./src/sys/process.c)
- **Features**: Priority-based scheduling, zero-malloc design, ISR-safe event posting.
- **Power**: [sleeping while idle](./docs/power.md), one setting (`PROCESS_CONF_SLEEP`) in the same words on every platform.
- **Platforms**: AVR (ATmega328P, ATmega2560, ATtiny85) and [the RP2040 and RP2350](./docs/rp2.md), with a scheduler on each core.

### 2. [Protothreads v2](./docs/protothreads.md) (Multitasking)
An enhanced version of Adam Dunkels' stackless coroutines, adding native exception handling.
- **Implementation**: [`src/sys/pt.h`](./src/sys/pt.h)
- **Features**: `PT_RAISE`, `PT_CATCH`, and `PT_FINALLY` for robust error management without stack overhead.

### 3. [Inter-Process Communication](./docs/ipc.md) (IPC)
Flexible primitives for data exchange between processes and ISRs.
- **Implementation**: [`src/sys/ipc.h`](./src/sys/ipc.h), [`src/sys/pt/pipe.h`](./src/sys/pt/pipe.h)
- [Message subscriptions](./docs/messages.md) let one producer feed multiple processes. Choose [shared channels](./docs/messages.md#shared-channels) for independent readers or [direct routes](./docs/messages.md#direct-routes) for small notifications. Both are opt-in.
- The shell shows `temp => log all` for messages and `log > serial:0` for a byte pipe.

### 4. [Event-Error Ontology](./docs/ontology.md)
A mathematically rigorous 8-bit taxonomy for system states, events, and errors.
- **Implementation**: [`src/sys/errors.h`](./src/sys/errors.h), [`src/sys/events.h`](./src/sys/events.h)
- **Reference**: [Common Error Codes](./docs/common-errors.md), [Common Events](./docs/common-events.md)

### 5. [Modules, Shell and Loader](./docs/loader.md)
Process types you connect instead of write, a command line for a running system, and modules that arrive over the serial line while the system runs.
- **Implementation**: [`src/mod/`](./src/mod), [`src/sys/module.h`](./src/sys/module.h), [`src/sys/elf.h`](./src/sys/elf.h), [`boot/`](./boot)
- **Features**: `ticker | blink` style pipes with `process_connect`, a shell that fits an ATtiny85, flash slots, a 2 KB bootloader that takes the unmodified `.elf` file.
- [Share the AVR ADC](./docs/adc.md) between `sense` and `vcc` while other processes run. A standalone C interface works without the scheduler.
- [Debounce buttons and read rotary encoders](./docs/buttons.md) in plain C or C++. The optional `button` process sends one byte per event.
- [Queue I²C transactions](./docs/i2c.md) from multiple clients in C or C++. Try the optional scheduler process with a simulated register device. [Measure temperature and draw a frame](./docs/i2c.md#sensor-and-display) on the same simulated bus. Use the optional [open-drain GPIO driver](./docs/i2c.md#gpio-controller) on a board.
- [Share an SPI bus](./docs/spi.md) across devices with different clock rates, modes and bit orders. Start with the standalone C or C++ queue and add the scheduler process, GPIO driver or [AVR and RP2 hardware controllers](./docs/spi.md#native-controllers) as needed.
- [Control a fan with fixed-point PI](./docs/pi.md) using four bytes of state. The optional `pi` process accepts byte samples and pauses integration when its output is blocked.
- **Small parts**: on an ATtiny85, 45 or 25 the shell moves to the PC and the part keeps a [port](./src/mod/port.h); three appliances show it: a [keeper](./examples/6-attiny/51-keeper) for another board, a [sentinel](./examples/6-attiny/52-sentinel) that sleeps and records, a [regulator](./examples/6-attiny/53-regulator).

### 6. [Unicode & UTF-8 Support](./docs/unicode.md)
Professional text handling ported from Plan 9, suitable for internationalized displays. UTF-8 everywhere, flash-resident classification tables, verified on-target under protosim.
- **Implementation**: [`src/lib/text/utf8.h`](./src/lib/text/utf8.h), [`src/lib/text/rune16.h`](./src/lib/text/rune16.h), [`src/lib/text/rune32.h`](./src/lib/text/rune32.h)
- [Read bounded UTF-8 records](./docs/records.md) from spans or IPC pipes. Validate LF and CRLF lines in place, or supply a buffer to keep their bytes.
- [Recover AVR settings](./docs/settings.md) after an interrupted EEPROM update. Opt into two copies and write one byte per scheduler turn.
- [UTF-8 regular expressions](./docs/regex.md) support streaming Thompson matching, [generated DFAs](./docs/regex.md#fixed-records-with-a-generated-dfa) for fixed record formats and bounded backtracking with numbered backreferences.

---

## 🛠️ Quick Start

### 1. Define your process
```cpp
#include <protoduino.h>
#include <sys/process.h>
#include <sys/tick.h>

// 1. Define process type with persistent state
PROCESS_DEFINE(blink, "Blinker", 2,
    uint8_t pin;
    uint16_t delay_ms;
);

// 2. Create an instance
PROCESS_INSTANCE(blink, blink_proc);

// 3. Implementation
PROCESS_THREAD(blink, ev, data) {
    process_blink_t *self = PROCESS_SELF(blink);
    PROCESS_BEGIN();

    self->pin = LED_BUILTIN;
    self->delay_ms = 1000;
    pinMode(self->pin, OUTPUT);

    while(1) {
        digitalWrite(self->pin, HIGH);
        PROCESS_WAIT_EVENT_UNTIL(millis() % (self->delay_ms * 2) > self->delay_ms);

        digitalWrite(self->pin, LOW);
        PROCESS_WAIT_EVENT_UNTIL(millis() % (self->delay_ms * 2) < self->delay_ms);
    }

    PROCESS_END();
}
```

### 2. Run the Kernel
```cpp
void setup() {
    process_init(NULL); // Initialize scheduler
    process_new(&process_type_blink, &blink_proc);
    tick_start();
}

void loop() {
    process_run();
    tick_run(); // Wake the process periodically to check millis()
}
```

---

## 🔬 Debugging with Protosim

[**Protosim**](https://github.com/jklarenbeek/protosim) runs compiled AVR firmware with simavr and [RP2040 and experimental RP2350 Arm firmware](./docs/rp2.md) with Bramble. Both backends can replay binary input and capture UART output. Symbolic debugging and profiling are AVR features.

### Why use Protosim?
- **AVR profiling** reports simulated cycles per symbol to help identify bottlenecks.
- **Symbolic Breakpoints**: Set breakpoints on C/C++ function names (e.g., `process_run`) instead of memory addresses.
- **Variable Watches**: Monitor the internal state of your processes in real-time.
- **Virtual UART** connects to a local PTY on Linux and macOS or a loopback TCP port on Windows.
- **GDB Integration**: Connect `avr-gdb` directly to the simulator for source-level step-debugging.

### Getting Started with Simulation
Most examples in this repository include a `.ino` file. These folders also define a virtual circuit (e.g., an Arduino Uno) that loads your compiled `.hex` or `.elf` file.

1. **Install Protosim**: Follow the instructions at [jklarenbeek/protosim](https://github.com/jklarenbeek/protosim).
2. **Compile your sketch**: Ensure you generate an `.elf` file (contains debugging symbols).
3. **Launch the simulator**:
   ```bash
   # Run a simulation using an example circuit
   protosim examples/1-protothreads/01-pt-wait-one-basic/01-pt-wait-one-basic.elf
   ```
4. On Windows, use PuTTY in raw mode with the printed TCP port or [run a scripted shell session](./docs/rp2.md#windows-uart).

---

## 📚 Documentation Index

| File | Description |
|------|-------------|
| [**Scheduler**](./docs/scheduler.md) | Kernel architecture, priority, and lifecycle. |
| [**Optimization campaign**](./docs/optimization-campaign.md) | AVR and RP2 measurements, regression tests and open work orders. |
| [**Board verification**](./docs/board-verification.md) | Build test images and compare UART, I²C and SPI recordings with the expected bytes and timing. |
| [**Library campaign**](./docs/library-campaign.md) | Reusable drivers, process adapters, examples and measured costs. |
| [**Fixed-point PI control**](./docs/pi.md) | Gains, sampling intervals, output limits and a cooling example with a replayable trace. |
| [**Memory diagnostics**](./docs/optimization-campaign.md#heap-gap-and-module-budgets) | How to read `free_mem()`, sketch sizes and module stack measurements. |
| [**Protothreads v2**](./docs/protothreads.md) | Exception handling, yielding, and state machines. |
| [**IPC**](./docs/ipc.md) | Deep dive into Messages and Pipes. |
| [**Message subscriptions**](./docs/messages.md) | Build flags, shell walkthrough, delivery policies, message lifetime and the ATtiny example. |
| [**Serial and UART**](./docs/serial.md) | Buffered I/O, receive callbacks and transmission progress. |
| [**Ontology**](./docs/ontology.md) | The mathematical framework for error/event duality. |
| [**Common Errors**](./docs/common-errors.md) | Comprehensive list of ontological error codes. |
| [**Common Events**](./docs/common-events.md) | Comprehensive list of ontological event codes. |
| [**RP2040 and RP2350**](./docs/rp2.md) | The port: what runs where, building with the Pico SDK or arduino-pico, a scheduler on each core. |
| [**Power**](./docs/power.md) | Sleeping while idle: the levels, what they are on an AVR, an ESP32 and an RP2040. |
| [**Modules, Shell and Loader**](./docs/loader.md) | Modules, the shell, flash slots, the bootloader and the host tools. |
| [**ELF Loader Design**](./docs/elf-loader-design.pdf) | Functional and technical design of the streaming ELF loader and the bootloader, with measurements. |
| [**The Examples**](./examples/README.md) | The examples as a course, track by track. |
| [**Unicode**](./docs/unicode.md) | UTF-8 codec strictness, rune16/rune32 tables, `PROTODUINO_UNICODE_LEVEL`. |
| [**Text examples**](./docs/text.md) | UTF-8 cursors, builders, Arduino streams and terminal output. |
| [**Regular expressions**](./docs/regex.md) | Thompson, generated DFA and backtracking engines, pattern compiler, byte spans and pipe validation. |
| [**mcurses**](./docs/mcurses.md) | Lean terminal output driver — VT/ANSI escapes over an `ipc_pipe_t`. |
| [**TUI**](./docs/tui.md) | Terminal layouts with damage tracking or optional UTF-8 screen diffs. |
| [**Shell campaign**](./docs/shell-campaign.md) | Process arguments, configurable modules and shell checks. |
| [**TUI Roadmap**](./docs/tui-roadmap.md) | Buffered rendering on Mega and RP2, memory costs and [UART timing comparisons](./docs/optimization-campaign.md#10-board-and-uart-comparison). |
| [**ANSI Parser**](./docs/ansi.md) | Near-full ANSI/VT input parser (DEC VT500 state machine, key decoding). |

---

## 📂 Project Structure

- `src/sys/`: Core kernel, protothreads, IPC, the ELF stream and the load thread.
- `src/mod/` contains process types for pipelines, including ticker, button, blink, upper, vcc, shell, loader, port, sense, pulse, smooth, limit, curve, pi, pwm, record and keeper.
- `src/lib/` contains utility libraries for UTF-8, input, I²C, SPI, math and ring buffers.
- `src/cpu/avr/`: Hardware-specific UART, clock and flash drivers.
- `boot/`: The bootloader and the script that builds it.
- `ld/`: Linker script of a loadable module.
- `tools/`: Host tools: build a module, talk to a shell, build and test sketches for the simulator.
- `examples/`: A course in seven tracks, from a single protothread to a system that loads modules and to appliances on an ATtiny ([overview](./examples/README.md)).
- `docs/`: In-depth technical references and specifications.

---

## 🤝 Contributing & License

Protoduino is an open-source project. See the [LICENSE](./LICENSE) file for distribution rights and jurisdictional restrictions.

*Developed by [jklarenbeek](https://github.com/jklarenbeek).*
