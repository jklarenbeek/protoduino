# Protoduino Serial and UART Architecture

The Protoduino serial communication subsystem is divided into two distinct layers to separate high-level buffering from low-level hardware interaction. It leverages a C99 macro-based template system to avoid code duplication while supporting multiple hardware UART instances natively.

## 1. Macro-based Template System (`src/cc.h`)
The project achieves C++-like templates in plain C99 by heavily utilizing preprocessor macros defined in `src/cc.h` (e.g., `CC_TMPL_PREFIX`, `CC_TMPL_FN`).

Instead of writing separate implementations for `serial0`, `serial1`, etc., the source files defining the logic (`serial_private_header.h`, `uart_private_impl.h`, etc.) are included multiple times. Before each inclusion, the `CC_TMPL_PREFIX` macro is redefined (e.g., `#define CC_TMPL_PREFIX serial0`). The macros then mangle the function and variable names, generating `serial0_open`, `serial1_open`, etc., automatically from a single source implementation.

## 2. Low-Level UART Interface (`src/cpu/avr/uart*`)
The hardware-specific implementation resides in the `cpu/avr/` directory, abstracting the AVR microcontroller's USART registers (`UDR0`, `UCSR0A`, etc.).

- **Files:** `uart.h`, `uart_private_header.h`, `uart_private_impl.h`, `uart0.c`, etc.
- **Responsibility:** Direct hardware control, baud rate calculation, and Interrupt Service Routines (ISRs).
- **Working:**
  - When a UART is opened via `uart0_open`, the registers are configured, and the TX/RX interrupts are enabled.
  - **ISRs:** The layer implements the `USART_RX_vect` and `USART_UDRE_vect` interrupts.
  - Instead of buffering data itself, the UART layer acts as a driver that invokes registered **callbacks**:
    - `on_rx_complete(uint_fast8_t data)`: Triggered when a byte is received.
    - `on_rx_error(uint_fast8_t err)`: Triggered on framing, parity, or overrun errors.
    - `on_tx_complete()`: Triggered when the transmit data register is empty, returning the next byte to send.

## 3. High-Level Serial Interface (`src/sys/serial*`)
The `sys/serial` layer sits on top of the `uart` layer, providing ring buffers and an easier-to-use stream-like API for the application.

- **Files:** `serial.h`, `serial_private_header.h`, `serial_private_impl.h`, `serial0.c`, etc.
- **Responsibility:** Asynchronous buffering for Reception (RX) and Transmission (TX).
- **Working:**
  - It maintains two instances of an 8-bit ring buffer (`RINGB8`) per UART: one for receiving (`rx`) and one for transmitting (`tx`).
  - **Reception:** It registers the `on_rx_complete` callback with the UART layer. When a byte arrives, the ISR fires, the callback is executed, and the byte is safely pushed into the `rx` ring buffer. The user can then read it asynchronously using `serial0_read8()`.
  - **Transmission:** When the user calls `serial0_write8(data)`, the byte is pushed into the `tx` ring buffer. The UART data register empty interrupt is then enabled using `tx_enable_int()`. The UART's ISR will repeatedly call the `on_tx_complete` callback to fetch bytes from the `tx` ring buffer until it is empty, at which point the interrupt disables itself.

---

## Practical Examples

Here are some examples of using the generated high-level API for `serial0` (the first hardware serial port). If you are using a chip like ATmega2560 which has multiple serial ports, `serial1`, `serial2`, and `serial3` provide the exact same functions.

### Example 1: Basic Initialization and Writing

To configure the serial port and write out simple arrays of bytes asynchronously.

```c
#include "sys/serial.h"

void setup_serial() {
    // Open serial0 at 115200 baud with 8 data bits, 1 stop bit, no parity
    serial0_open(115200);
}

void send_greeting() {
    const uint8_t msg[] = {'H', 'e', 'l', 'l', 'o', '\n'};

    // Check if there is enough space in the Tx buffer
    if (serial0_write_available() >= sizeof(msg)) {
        for (int i = 0; i < sizeof(msg); i++) {
            serial0_write8(msg[i]);
        }
    }
}
```

### Example 2: Polled Reading

The simplest way to use the serial interface is to poll it for incoming bytes within your main loop.

```c
#include "sys/serial.h"

void loop() {
    // Echo one byte per turn when there is room to send it.
    if (serial0_read_available() && serial0_write_available()) {
        int_fast16_t data = serial0_read8();

        // Echo the data back if it's valid
        if (data != -1) {
            serial0_write8((uint_fast8_t)data);
        }
    }
}
```

### Example 3: Immediate Callback Handling (Preempting the Buffer)

Instead of relying solely on the receive ringbuffer over long cycles, you can provide an `on_recieved` callback. This function will be called immediately from the Interrupt Service Routine (ISR) when a new byte arrives.

**Note:** Interrupts are suspended while this runs, so keep it extremely short! Returning `true` prevents the byte from being placed in the ringbuffer.

```c
#include "sys/serial.h"

volatile bool escape_character_received = false;

// Called directly from the UART ISR
bool my_serial_rx_callback(uint_fast8_t data) {
    if (data == '\x1b') { // e.g., Esc key
        escape_character_received = true;
        // Return true to "consume" the byte so it doesn't go into the RX buffer
        return true;
    }
    // Return false to let the serial subsystem place it into the normal RX buffer
    return false;
}

void setup() {
    serial0_open(115200);
    // Bind the callback
    serial0_on_recieved(my_serial_rx_callback);
}
```

### Example 4: Writing larger integers

The Protoduino `serial` subsystem provides helper utilities to correctly write (and read) 16, 24, and 32-bit types, managing byte-order implicitly over the UART for you.

```c
#include "sys/serial.h"

void send_sensor_data(uint32_t sensor_value_32bit) {
    // write32 will queue 4 bytes sequentially to the TX buffer
    if (serial0_write_available() >= 4) {
        serial0_write32(sensor_value_32bit);
    }

    // Request progress without waiting for the last byte on the wire.
    serial0_flush();
}
```

`serial0_flush()` returns a count of pending software bytes. With interrupts
enabled, the driver hands transmission to the UART. On AVR with interrupts
masked it can move one byte per call if the register is ready. Hardware
may still be transmitting after the software ring is empty.
