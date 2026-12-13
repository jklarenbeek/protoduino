# Board verification campaign

Use the same firmware for each measurement and its replay. The UART
workloads run on ATmega2560, RP2040 and RP2350. The bus probes also run
on ATmega328P. The programs in this kit are tests. They replace the
sketch when installed. No build or analysis command here flashes a board.

## Router

| Order | Depends on | Accept when |
|---|---|---|
| Optimization 10 and TUI 08 | Simulator references and matching board images | The eleven UART recordings match the terminal bytes and the report includes board timing deltas, concurrent scans and the measured line rates. |
| Library 03a | Shared I²C queue and GPIO driver | The physical capture shows the held clock, recovery, both combined transactions and release. Repeat with a register device. |
| Library 03c | Shared SPI queue and drivers | Both native and GPIO traces show cancellation inside the byte and the correct reply for the next client. Record both data lines, the clock and both selects. |

Keep a separate directory per board and session. Record the board model,
MCU, clock, adapter, firmware digest, wiring, analyzer sample rate and
original files. A successful replay of a simulator file cannot establish
a physical measurement.

## Prepare a kit

In a checkout, use the AVR tools, Pico SDK 2.2.0, Arm GNU 14.2,
Protosim v1.0.10, Node.js, Python 3 and picotool 2.2.0. The RP2 build
uses `PICO_SDK_PATH`. Run the following in a fresh output directory or
preserve previous builds before regenerating them.

```sh
bash tools/test_board_uart.sh host avr rp2
BOARD_PEER=0 BOARD_RATES=115200 bash tools/test_board_uart.sh rp2
bash tools/test_board_bus.sh host avr rp2
python3 -B tools/board_kit.py tools/out/board-kit.zip
```

With a prebuilt zip, extract it and start here. The `firmware` directory
contains nine Intel HEX and fourteen UF2 images. The `references`
directory contains eleven simulated UART byte streams. Run the following
from the extracted directory. The capture tools need only Python 3 for
saved files. Live serial recording also needs pyserial.

```sh
sha256sum -c SHA256SUMS
mkdir -p measured
```

Choose the matching MCU and harness before installing an image. Use only
an isolated test setup. Disconnect unrelated devices. Connect common ground
and observe UART0 TX with a compatible receiver at 8N1. Leave adapter TX
disconnected. On RP2 UART0 TX is GP0 and the SPI probe uses GP1 as a
select. The AVR images assume 16 MHz. The RP2040 and RP2350 images target
Pico and Pico 2 Arm respectively. The RP2350 images include picotool's
RP2350-E10 compatibility block.

Start recording before the test runs. Each sketch prints one report.
Opening a port can reset some boards. The recorder sends no protocol
bytes, refuses to overwrite a file and preserves incomplete recordings.
Use a fresh filename for a retry.

## 10 and TUI 08 · UART

Use the `board_uart` image and reference with matching filenames. The
number in the filename is the baud rate. A `p1` build scans the same
UTF-8 bytes on core 1 during 32 foreground scan rounds. A `p0` build
uses one core. Capture at 9600, 115200 and 1000000 baud with the normal
build for each target, then repeat at 115200 with the two RP2 controls.

```sh
name=board_uart-rp2040-115200-p1.bin
python3 tools/board_uart.py "references/$name" --port /dev/ttyUSB0 --save "measured/$name"
python3 tools/board_uart.py "references/$name" --capture "measured/$name"
python3 tools/board_trace.py uart measured/uart.csv --chip rp2040 --uart "measured/$name" --reference "references/$name"
# Once all eleven files are present
python3 tools/board_uart.py references --matrix measured
```

The expected frame sizes are 770, zero and seven bytes. The event count
must equal 36 plus the TX retries. Compare event delay and scan duration
in microseconds, including differences between single-core and dual-core
runs. The CPU clock in the report is the configured clock. Only the TX
trace measures the physical baud rate. Save each trace alongside its raw
UART file, using a distinct name for each run.

## 03a Register reads and recovery

Select the `I2C-pins` image. Connect the two pairs in the table. Fit
external pull-ups to the appropriate logic supply on SCL and SDA. Each
line is released or pulled low. The second pin pair acts as a test
peripheral and observes the actual lines.

| MCU | SCL pair | SDA pair |
|---|---|---|
| ATmega328P or ATmega2560 | PB0 to PB2 | PB1 to PB3 |
| RP2040 or RP2350 | GP2 to GP4 | GP3 to GP5 |

Start with the bus idle. The second pair holds SCL low while the controller
cancels a waiter, resubmits it, cancels the active client and times out
the next one. It then holds SDA until the third recovery pulse. Two
queued reads select registers 3 and 4 at address `0x48`. Each uses a
repeated START, an ACK, a final NACK and a STOP. The expected bytes are
`a5 c3` and `5a 3c`. Both lines must return high.

```sh
python3 tools/board_uart.py --bus-report --port /dev/ttyUSB0 --save measured/i2c.bin
python3 tools/board_trace.py i2c measured/i2c.csv --chip rp2040 --uart measured/i2c.bin
```

For the external test, use a dedicated peripheral supporting these combined
two-byte reads. Check its register semantics first. Keep both pin pairs
connected for the fault sequence. In a checkout, compile separately with
`BOARD_EXTERNAL=1` to disable the local replies. Set the seven-bit
`BOARD_ADDRESS` and first `BOARD_REGISTER` to suit the device. Pass
`--address` and `--register` to the trace checker. Verify the four
reported bytes against the device as well as against the trace.

```sh
bash tools/build_rp2.sh rp2040 tools/tests/board_bus.ino -DBOARD_BUS=1 -DBOARD_EXTERNAL=1 -DBOARD_ADDRESS=0x48 -DBOARD_REGISTER=3
```

## 03c SPI

Remove the I²C harness. Use a single MOSI-to-MISO jumper, observe both
ends, and leave the selects connected only to analyzer inputs. Run the
`SPI-pins` image for native SPI, then the `GPIO-pins` image for software
SPI. Start each trace with both selects high.

| MCU | SCK | MOSI | MISO | CS_A | CS_B |
|---|---|---|---|---|---|
| ATmega328P | PB5 | PB3 | PB4 | PB2 | PB1 |
| ATmega2560 | PB1 | PB2 | PB3 | PB0 | PB4 |
| RP2040 or RP2350 | GP2 | GP3 | GP4 | GP1 | GP5 |

A sends `d6` and cancels while B is queued. The first complete transfer
must return `96 53`. Eight complete exchanges alternate B and A. Modes
0, 1, 2 and 3 use MSB first, then modes 1, 2, 3 and 0 use LSB first.
Native rate limits are 125, 250, 500 and 1000 kHz. GPIO limits are
5, 10, 20 and 40 kHz. Each set repeats for the second bit order.

```sh
python3 tools/board_uart.py --bus-report --port /dev/ttyUSB0 --save measured/spi.bin
python3 tools/board_trace.py spi measured/spi.csv --chip rp2040 --uart measured/spi.bin --resolution-ns 20
python3 tools/board_uart.py --bus-report --port /dev/ttyUSB0 --save measured/gpio.bin
python3 tools/board_trace.py gpio measured/gpio.csv --chip rp2040 --uart measured/gpio.bin --resolution-ns 20
```

Software SPI cancels after six edges. Native SPI requests cancellation
24 µs after issuing the byte. The analyzer must show 1–15 edges with A
selected. If the board misses this window, record the failure and adjust
`BOARD_CANCEL_US` for that board. For example, in the checkout run
`BOARD_MODES=2 BOARD_CANCEL_US=16 bash tools/test_board_bus.sh atmega328p`.
Preserve each revision of the image with its trace.

## Capture format and limits

Export digital CSV in seconds. Use one of these headers. Additional
columns are allowed. The first sample must contain the idle levels.

```text
time_s,TX
time_s,SCL,SDA
time_s,SCK,MOSI,MISO,CS_A,CS_B
```

`Time [s]` is also accepted as the first heading. Use strictly increasing
timestamps, binary levels and one complete run per file. Include every
transition. For SPI use at least 20 samples per fastest bit. Set
`--resolution-ns` to the actual sampling interval, for example 20 at
50 MS/s. It allows one sample of clock quantization error. The UART
checker compares each character's transitions against the recorded
bytes and reports the median measured rate. Digital exports cannot
measure voltage margins or analog rise times.

The bus checker requires a matching `PINS` report. The build harness
also makes `MODEL` controls for simulation. These use virtual GPIO wires,
RP2 internal loopback or AVR register checks and are excluded from the kit.
