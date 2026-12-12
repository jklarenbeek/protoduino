# Protoduino Text Library (`src/lib/text/`)

The `text` library provides a comprehensive, memory-constrained suite of tools for handling Unicode, UTF-8 strings, and Virtual Terminal (VT100) manipulation. It was explicitly designed for embedded environments (like the AVR microcontroller on Arduino), taking great care to avoid dynamic memory allocation (no heap, no Variable Length Arrays) and to aggressively keep state locally within the stack or flash memory (PROGMEM).

## Core Modules

### 1. Unicode Constants and Classification (`rune16.h`, `rune32.h`)
Unicode characters are referred to as `runes`.
- **`rune16_t`**: A 16-bit code point covering the Basic Multilingual Plane (BMP) (U+0000 to U+FFFF). Sufficient for almost all standard text and languages. Includes functions to classify characters (e.g. `rune16_isspace`, `rune16_isalpha`) and manipulate them (`rune16_toupper`).
- **`rune32_t`** represents code points through U+10FFFF. `rune32_isemoji()` classifies individual code points. A displayed emoji can contain several code points.

### 2. UTF-8 codec and string operations (`utf8.h`)
Translates arrays of physical 8-bit bytes (UTF-8 encoding) back and forth into 16-bit or 32-bit runes.
- It features `utf8_torune16` and `utf8_fromrune16` (and their `32` equivalents) to decode and encode single runes.
- Safe, standard-library-like string functions operating on UTF-8 strings: `utf8_strlen()` (counts runes, not bytes), `utf8_strcmp()`, `utf8_strchr()`, and `utf8_valid()`.

### 3. Iteration and Buffer Building (`utf8_iter.h`)
Because memory is tight, the library provides O(1) SRAM iterators to traverse or generate strings without allocating buffers dynamically.
- **`utf8_cursor_t`** is a read-only iterator with two pointers, four bytes on classic AVR. It supports terminated strings, bounded spans and flash strings (`utf8_cursor_initP`).
- **`utf8_builder_t`**: A safe buffered writer for creating new UTF-8 strings locally on the stack.

### 4. Arduino Stream Integration (`utf8_stream.h`)
Provides drop-in functions for integrating the UTF-8 text layer with the typical Arduino `Stream` (like `Serial0`).
- **`utf8_getr(Stream *st, rune16_t *rune)`** reads one rune when enough bytes are available. Retry on zero and handle negative error codes.
- **`utf8_putr(Stream *st, rune16_t rune)`**: Encodes and writes a single rune directly to a stream.
- **`utf8_puts_P(Stream *st, const rune16_t *rune)`**: Directly prints PROGMEM-based runes.

### 5. Terminal input and output
- [`ansi.h`](ansi.md) parses incoming escape sequences. `vtkeys.h` defines key codes such as `KEY_ENTER` and `KEY_F1`.
- **`vtout.h`**: A vast collection of ANSI/DEC VT100, VT220, and VT420 control codes defined as immediate string literals. Perfect for dropping into serial output sequences to colorize text, move the cursor, or clear the screen.

---

## Practical Examples

### Example 1: Zero-allocation string traversal (Filtering ASCII / Whitespace)

Instead of moving large arrays around, use `utf8_cursor_t`.

```c
#include "lib/text/utf8_iter.h"

void count_alphabetic_runes(const char* utf8_text) {
    utf8_cursor_t cur;
    utf8_cursor_init(&cur, utf8_text);

    rune16_t r;
    int alpha_count = 0;

    // Zero-allocation iteration
    while (utf8_cursor_next(&cur, &r)) {
        if (rune16_isalpha(r)) {
            alpha_count++;
        }
    }
}
```

### Example 2: Building UTF-8 Strings safely into standard arrays

Using the `utf8_builder_t` prevents buffer overruns when constructing highly dynamic content.

```c
#include "lib/text/utf8_iter.h"

void build_greeting(void) {
    char buffer[64];
    utf8_builder_t b;

    // Reserve buffer and ensure final null-termination
    utf8_builder_init(&b, buffer, sizeof(buffer));

    // Example: add a 16-bit code point
    utf8_builder_put(&b, 0x00A1);    // '¡' Inverted Exclamation
    utf8_builder_putc(&b, 'H');
    utf8_builder_putc(&b, 'i');
    utf8_builder_putc(&b, ' ');

    utf8_builder_finish(&b);

    // buffer now contains: "¡Hi " (encoded in UTF-8 safely)
}
```

### Example 3. Scanning 32-bit runes

Standard 16-bit runes cannot handle four-byte emoji sequences. The library handles them through the explicit `_32` or `32_t` layer.

```c
#include "lib/text/utf8.h"

void scan_for_emoji(const char* text) {
    rune32_t r;
    uint8_t bytes_advanced;

    // Loop through memory
    while (*text) {
        bytes_advanced = utf8_torune32(&r, text);

        if (rune32_isemoji(r)) {
            // Identified an emoji natively without large allocation arrays!
        }

        text += bytes_advanced;
    }
}
```

### Example 4: Stream and Cursor Integration

Reading streams correctly when multi-byte encoded UTF-8 strings are received.

```c
#include "sys/serial.h"
#include "lib/text/utf8_stream.h"

void read_serial_interface(Stream *serial) {
    rune16_t character;

    // Non-blocking read (returns # of bytes read, or 0 / ERR if missing)
    int8_t status = utf8_getr(serial, &character);

    if (status > 0) {
        // Echo the character but in upper case!
        rune16_t upper = rune16_toupper(character);
        utf8_putr(serial, upper);
    }
}
```

### Example 5: Beautiful Terminal Output (`vtout.h`)

Outputting VT-commands to format standard text (assuming ANSI terminals are connected on the receiving end). `vtout.h` defines literal macros that concatenate flawlessly.

```c
#include "sys/serial.h"
#include "lib/text/vtout.h"

void display_welcome() {
    // Clear screen and go home, followed by red text
    static const char welcome[] = VT_ED_ALL VT_HOME VT_FG_RED "Welcome to Protoduino" VT_SGR_RESET;
    static size_t sent = 0;
    while (sent < sizeof(welcome) - 1 && serial0_write8((uint8_t)welcome[sent]))
        ++sent;
}
```

Call `display_welcome()` on each turn until the whole string fits through
the TX ring. The saved position lets the next call resume without copying
the bytes into a second buffer.
