# TUI — Terminal User Interface Layout Engine
### Damage-Tracked • Clay-Inspired • UTF-8 Native • Zero Malloc

---

> **STATUS (implemented & verified).** The full pipeline works end to end:
> `tui_begin_layout → TUI()/TUI_TEXT/TUI_SCROLL → tui_end_layout →
> tui_compute_layout → tui_render_frame`. Damage tracking is real (an
> unchanged frame emits **zero** bytes; a localized change repaints only the
> affected subtree). See the runnable smoke test
> [`examples/7-text-ui/22-tui-render`](../examples/7-text-ui/22-tui-render/22-tui-render.ino),
> which renders a header / bordered body / scroll log / status bar and is
> validated head-less under protosim, and the tests of
> [`examples/7-text-ui/25-tui-robust`](../examples/7-text-ui/25-tui-robust/25-tui-robust.ino).
> Both build for an Arduino Uno with the default sizes.
> The [optional screen buffer](#76-optional-screen-diffs) supports wide
> text and smaller updates on the Mega, RP2040 and RP2350.
>
> **API note.** The declarative macros take **pointers to config structs**,
> built as compound literals — there is no `TUI_LAYOUT()`/`TUI_STYLE()`
> macro. The shape is:
> ```c
> TUI(TUI_ID("id"),
>     &(tui_layout_config_t){ .width = TUI_SIZING_GROW(), .height = ... },
>     &(tui_style_config_t){ .attr = ..., .border = TUI_BORDER_SINGLE })
> { /* children */ }
> ```
> All examples below use this real API.

---

## Table of Contents

1. [Overview](#1-overview)
2. [Architecture](#2-architecture)
3. [Quick Start](#3-quick-start)
4. [Layout System](#4-layout-system)
5. [Styling](#5-styling)
6. [Scroll Buffers](#6-scroll-buffers)
7. [Damage Tracking](#7-damage-tracking) and [Optional Screen Diffs](#76-optional-screen-diffs)
8. [Memory Budget](#8-memory-budget)
9. [Integration with Protoduino Processes](#9-integration-with-protoduino-processes)
10. [API Reference](#10-api-reference)

---

## 1. Overview

The Protoduino **TUI library** is a Clay-inspired, damage-tracked, UTF-8 native terminal user interface layout engine designed for resource-constrained microcontrollers. It lets you describe screen layouts using a declarative macro API — no manual cursor arithmetic, no hand-coded VT escape sequences, no dynamic memory allocation.

### What makes this TUI different

| Property | Detail |
|---|---|
| **Clay-inspired macros** | Declare your UI tree with nested `TUI() { ... }` blocks. The engine computes positions and sizes automatically. |
| **Damage tracking** | Only changed elements are re-rendered. Unchanged regions produce zero VT output. |
| **UTF-8 native** | Text is stored and measured as UTF-8 byte ranges. No intermediate rune16/rune32 buffers. |
| **Zero malloc** | All buffers are caller-allocated. The element array, render queue, and scroll buffers are static. |
| **Integer-only math** | All layout calculations use `uint8_t` / `int16_t` arithmetic. No floating point. |
| **Instance-parameterized** | No global state. Multiple TUI contexts can coexist (e.g., dual-screen setups). |

The TUI library sits above `mcurses` in the protoduino stack. User code describes a layout tree; the engine computes element positions; the damage renderer emits only the VT sequences needed to update changed regions via mcurses, which writes to an `ipc_pipe_t`.

> **TARGET HARDWARE** — All examples assume an AVR ATmega328P (Arduino Uno) or ATmega2560 (Mega) unless stated otherwise. The TUI compiles clean on ARM Cortex-M, ESP32, and host GCC for unit testing via protosim.

---

## 2. Architecture

### 2.1 Pipeline overview

The TUI rendering pipeline is a unidirectional data flow from user layout declarations to terminal output:

```mermaid
flowchart LR
    user["User Code\n(TUI macros)"]
    layout["tui_layout\n(compute sizes\n& positions)"]
    dirty["Damage Check\n(dirty flags)"]
    render["tui_render\n(render commands)"]
    mcurses["mcurses\n(VT sequences)"]
    pipe["ipc_pipe_t\n(TX buffer)"]
    uart["UART / PTY\n(terminal)"]

    user --> layout --> dirty --> render --> mcurses --> pipe --> uart
```

### 2.2 Component responsibilities

| Component | File | Responsibility |
|---|---|---|
| **tui.h** | `src/lib/tui/tui.h` | Umbrella header that pulls in the layout, render, and scroll modules. |
| **tui_layout.h/.c** | `src/lib/tui/tui_layout.*` | Core types (`tui_context_t`, `tui_element_t`), the declarative macros (`TUI_CTX`, `TUI`, `TUI_TEXT`, `TUI_SCROLL`), config structs, the integer flexbox layout engine, and the damage diff. |
| **tui_render.h/.c** | `src/lib/tui/tui_render.*` | Damage-tracked renderer. Walks the element tree, skips clean elements, emits mcurses draw calls for dirty ones. |
| **tui_scroll.h/.c** | `src/lib/tui/tui_scroll.*` | Scrollable text buffer (`tui_scrollbuf_t`). Ring-buffer of UTF-8 text lines for shell output, logs, etc. |
| **mcurses.h** | `src/lib/text/mcurses.h` | Low-level terminal abstraction. Cursor movement, attributes, character output via `ipc_pipe_t`. |

### 2.3 Data flow diagram

```mermaid
sequenceDiagram
    participant App as Application Code
    participant TUI as tui_context_t
    participant Layout as tui_compute_layout()
    participant Render as tui_render_frame()
    participant Scr as mcurses_t
    participant Pipe as ipc_pipe_t (TX)

    App->>TUI: tui_begin_layout / TUI_CTX{ TUI() / TUI_TEXT / TUI_SCROLL } / tui_end_layout
    Note over TUI: Element tree populated<br/>in static array
    App->>Layout: tui_compute_layout(&tui)
    Layout->>TUI: Compute rects for all elements
    App->>Render: tui_render_frame(&tui, &rq, &scr)
    Render->>TUI: Walk elements, check dirty flags
    Render->>Scr: move_ex, attrset_ex, addstr_ex (dirty only)
    Scr->>Pipe: VT escape bytes
    Note over Pipe: ISR / TX drains pipe to terminal
```

---

## 3. Quick Start

### 3.1 Complete minimal example

```c
#include <protoduino.h>
#include "lib/text/mcurses.h"
#include "lib/tui/tui_layout.h"
#include "lib/tui/tui_render.h"
#include "lib/tui/tui_scroll.h"

/* 1. Allocate I/O buffers and instances */
static uint8_t tx_buf[128], rx_buf[32];
static ipc_pipe_t tx_pipe, rx_pipe;
static mcurses_t scr;
static tui_context_t tui;
static tui_render_queue_t rq;

void setup(void) {
    /* 2. Initialise pipes, mcurses, and the TUI context */
    ipc_pipe_init(&tx_pipe, tx_buf, sizeof(tx_buf), NULL, NULL);
    ipc_pipe_init(&rx_pipe, rx_buf, sizeof(rx_buf), NULL, NULL);
    mcurses_init(&scr, &tx_pipe, &rx_pipe, 24, 80);
    initscr_ex(&scr);
    tui_init(&tui, 24, 80);
    tui_render_init(&rq);
}

void render_ui(void) {
    /* 3. Declare UI layout.
     *    tui_begin_layout() opens the frame; TUI_CTX(&tui){...} binds the
     *    context for the TUI()/TUI_TEXT() macros; tui_end_layout() closes it. */
    tui_begin_layout(&tui);

    TUI_CTX(&tui) {
        TUI(TUI_ID("root"),
            &(tui_layout_config_t){ .width  = TUI_SIZING_GROW(),
                                    .height = TUI_SIZING_GROW(),
                                    .direction = TUI_DIR_TOP_TO_BOTTOM },
            &(tui_style_config_t){ .attr = MCURSES_ATTR_NORMAL })
        {
            /* Header — fixed 1-row bar */
            TUI(TUI_ID("header"),
                &(tui_layout_config_t){ .width  = TUI_SIZING_GROW(),
                                        .height = TUI_SIZING_FIXED(1) },
                &(tui_style_config_t){ .attr = MCURSES_ATTR_REVERSE })
            {
                TUI_TEXT("  Protoduino Shell v2.0", MCURSES_ATTR_REVERSE);
            }

            /* Body — takes remaining space */
            TUI(TUI_ID("body"),
                &(tui_layout_config_t){ .width  = TUI_SIZING_GROW(),
                                        .height = TUI_SIZING_GROW() },
                &(tui_style_config_t){ .attr = MCURSES_ATTR_NORMAL })
            {
                TUI_TEXT("Welcome to the TUI.", MCURSES_ATTR_NORMAL);
            }

            /* Status bar — fixed 1-row bar */
            TUI(TUI_ID("status"),
                &(tui_layout_config_t){ .width  = TUI_SIZING_GROW(),
                                        .height = TUI_SIZING_FIXED(1) },
                &(tui_style_config_t){ .attr = MCURSES_ATTR_REVERSE |
                                               MCURSES_FG(7) | MCURSES_BG(5) })
            {
                TUI_TEXT("  Ready", MCURSES_ATTR_REVERSE);
            }
        }
    }

    tui_end_layout(&tui);

    /* 4. Compute layout (+ damage diff) and render only dirty elements */
    tui_compute_layout(&tui);
    tui_render_frame(&tui, &rq, &scr);
}
```

> **Text in flash.** On an AVR a string literal costs its length in RAM as
> well as in flash. Labels that never change belong in flash:
> `TUI_TEXT_F(" Protoduino TUI", MCURSES_ATTR_REVERSE)` keeps the literal
> there, and `TUI_TEXT_P(label_P, attr)` takes a pointer to a `PROGMEM`
> string. They are measured, laid out and drawn like text in RAM.

> The text-attribute argument to `TUI_TEXT(str, attr)` styles the glyphs
> themselves; the container's `tui_style_config_t.attr` styles its background
> fill and border. They are independent.

> **Arduino sketches with AVR GCC 7.3** need fields in declaration order
> without gaps. Start a layout with `.width` and `.height`, then add
> `.direction`, `.padding` and `.gap` as needed. For a border, set
> `.attr = MCURSES_ATTR_NORMAL` before `.border`. You can omit trailing
> fields. Run `python3 tools/tests/test_tui_examples.py` to check the
> layout examples with your installed `avr-g++`.

### 3.2 What happens under the hood

1. `tui_begin_layout()` resets the element counter and opens a new frame.
2. `TUI_CTX(&ctx) { ... }` binds the context to the implicit `_tui_ctx` used by the `TUI()` / `TUI_TEXT()` / `TUI_SCROLL()` macros.
3. Each `TUI()` macro pushes one `tui_element_t` into the context's static array, recording parent/child relationships, the layout config, and style.
4. `TUI_TEXT(str, attr)` attaches a UTF-8 string pointer in RAM and its glyph attribute; `TUI_TEXT_P(str_P, attr)` and `TUI_TEXT_F("literal", attr)` the same for a string in flash. `TUI_SCROLL(sb, attr)` attaches a scroll buffer.
5. `tui_end_layout()` closes the tree.
6. `tui_compute_layout()` walks the tree top-down, resolving sizes and computing `(x, y, w, h)` for every element, then runs the **damage diff** (signature comparison vs. the previous frame).
7. `tui_render_frame()` walks the tree again, skipping clean elements and drawing only dirty ones via mcurses.

---

## 4. Layout System

### 4.1 Sizing modes

Every element has independent sizing for width and height. Four modes are available. Each macro yields a `tui_size_t` value assigned to `.width` / `.height` of a `tui_layout_config_t`:

| Mode | Macro(s) | Behaviour |
|---|---|---|
| **Fixed** | `TUI_SIZING_FIXED(n)` | Element is exactly `n` rows or columns. |
| **Grow** | `TUI_SIZING_GROW()` / `TUI_SIZING_GROW_MIN(min)` | Element expands to fill remaining space (optional minimum). Remaining space is divided among siblings that GROW. |
| **Fit** | `TUI_SIZING_FIT()` / `TUI_SIZING_FIT_MAX(max)` | Element shrinks to fit its content (text length or children), optionally capped at `max`. |
| **Percent** | `TUI_SIZING_PERCENT(pct)` | Element takes `pct`% of its parent's inner dimension. Integer percentage (1–100). |

> Note `TUI_SIZING_GROW()` and `TUI_SIZING_FIT()` take **no** argument; use the `_MIN`/`_MAX` variants to supply a bound.

### 4.2 Direction

Each container element has a **direction** (`tui_layout_config_t.direction`) that controls how its children are arranged:

| Direction | Constant | Meaning |
|---|---|---|
| Column | `TUI_DIR_TOP_TO_BOTTOM` | Children stack vertically (top to bottom). **Default.** |
| Row | `TUI_DIR_LEFT_TO_RIGHT` | Children flow horizontally (left to right). |

### 4.3 Padding, gap, and borders

Layout fields live in `tui_layout_config_t`; the border lives in `tui_style_config_t` (the third `TUI()` argument):

```c
TUI(TUI_ID("box"),
    &(tui_layout_config_t){ .width   = TUI_SIZING_GROW(),
                            .height  = TUI_SIZING_GROW(),
                            .direction = TUI_DIR_TOP_TO_BOTTOM,
                            .padding = 1,        /* uniform, all four sides */
                            .gap     = 0 },
    &(tui_style_config_t){ .attr   = MCURSES_ATTR_NORMAL,
                           .border = TUI_BORDER_SINGLE })
{ /* ... */ }
```

| Field | Where | Type | Description |
|---|---|---|---|
| `padding` | `tui_layout_config_t` | `uint8_t` | **Uniform** inset (all four sides) in cells. Reduces inner area. |
| `gap` | `tui_layout_config_t` | `uint8_t` | Space inserted between sibling children along the layout direction. |
| `border` | `tui_style_config_t` | `uint8_t` (`tui_border_style_t`) | Border style drawn around the element. Consumes 1 cell on each side. |

> Padding is a single `uint8_t` applied to all sides — there is no per-side `tui_padding_t`.

### 4.4 Border styles

`tui_border_style_t`, set on `tui_style_config_t.border`:

| Constant | Value | Appearance |
|---|---|---|
| `TUI_BORDER_NONE` | 0 | No border drawn. |
| `TUI_BORDER_SINGLE` | 1 | `┌─┐│ │└─┘` — single-line Unicode box drawing. |
| `TUI_BORDER_DOUBLE` | 2 | `╔═╗║ ║╚═╝` — double-line Unicode box drawing. |
| `TUI_BORDER_ROUND` | 3 | `╭─╮│ │╰─╯` — rounded-corner Unicode box drawing. |

> **UTF-8** — Border characters are emitted as UTF-8 byte sequences via mcurses; the terminal must support Unicode box-drawing. (There is no ASCII-only border style.)

### 4.5 Layout examples

#### Full-width header + body + footer

```c
TUI(TUI_ID("root"), &(tui_layout_config_t){ .width = TUI_SIZING_GROW(),
                                             .height = TUI_SIZING_GROW(),
                                             .direction = TUI_DIR_TOP_TO_BOTTOM }, NULL) {
    const tui_layout_config_t bar = { .width = TUI_SIZING_GROW(), .height = TUI_SIZING_FIXED(1) };
    const tui_layout_config_t body = { .width = TUI_SIZING_GROW(), .height = TUI_SIZING_GROW() };
    TUI(TUI_ID("hdr"),  &bar,  NULL) { /* ... */ }
    TUI(TUI_ID("body"), &body, NULL) { /* ... */ }
    TUI(TUI_ID("ftr"),  &bar,  NULL) { /* ... */ }
}
```

```
┌──────────────────────────────────────┐
│ Header (1 row, FIXED)                │  ← row 0
├──────────────────────────────────────┤
│                                      │
│ Body (GROW — fills remaining)        │  ← rows 1..22
│                                      │
├──────────────────────────────────────┤
│ Footer (1 row, FIXED)                │  ← row 23
└──────────────────────────────────────┘
```

#### Two-column layout (sidebar + content)

```c
TUI(TUI_ID("root"), &(tui_layout_config_t){ .width = TUI_SIZING_GROW(),
                                             .height = TUI_SIZING_GROW() }, NULL) {
    const tui_layout_config_t bar = { .width = TUI_SIZING_GROW(), .height = TUI_SIZING_FIXED(1) };
    TUI(TUI_ID("hdr"), &bar, NULL) { /* ... */ }

    TUI(TUI_ID("cols"), &(tui_layout_config_t){ .width = TUI_SIZING_GROW(),
                                                .height = TUI_SIZING_GROW(),
                                                .direction = TUI_DIR_LEFT_TO_RIGHT }, NULL) {
        TUI(TUI_ID("sidebar"), &(tui_layout_config_t){ .width = TUI_SIZING_FIXED(20),
                                                       .height = TUI_SIZING_GROW() },
                               &(tui_style_config_t){ .attr = MCURSES_ATTR_NORMAL,
                                                      .border = TUI_BORDER_SINGLE }) { /* ... */ }
        TUI(TUI_ID("content"), &(tui_layout_config_t){ .width = TUI_SIZING_GROW(),
                                                       .height = TUI_SIZING_GROW() }, NULL) { /* ... */ }
    }

    TUI(TUI_ID("ftr"), &bar, NULL) { /* ... */ }
}
```

```
┌──────────────────────────────────────┐
│ Header                               │
├──────────────┬───────────────────────┤
│              │                       │
│  Sidebar     │  Content              │
│  (20 cols)   │  (GROW)               │
│              │                       │
├──────────────┴───────────────────────┤
│ Footer                               │
└──────────────────────────────────────┘
```

#### Nested panels

```c
TUI(TUI_ID("panel"),
    &(tui_layout_config_t){ .width   = TUI_SIZING_PERCENT(50),
                            .height  = TUI_SIZING_GROW(),
                            .direction = TUI_DIR_TOP_TO_BOTTOM,
                            .padding = 1 },           /* uniform inset */
    &(tui_style_config_t){ .attr = MCURSES_ATTR_NORMAL, .border = TUI_BORDER_SINGLE }) {
    TUI(TUI_ID("title"), &(tui_layout_config_t){ .width = TUI_SIZING_GROW(),
                                                 .height = TUI_SIZING_FIXED(1) }, NULL) {
        TUI_TEXT(" Panel Title ", MCURSES_ATTR_BOLD);
    }
    TUI(TUI_ID("inner"), &(tui_layout_config_t){ .width = TUI_SIZING_GROW(),
                                                 .height = TUI_SIZING_GROW() }, NULL) {
        TUI_TEXT("Panel content goes here.", MCURSES_ATTR_NORMAL);
    }
}
```

### 4.6 Layout computation algorithm

```mermaid
flowchart TD
    start["tui_compute_layout(&tui)"]
    pass1["Pass 1: Resolve FIXED & PERCENT\nsizes for all elements"]
    pass2["Pass 2: Resolve FIT sizes\n(measure text content, children)"]
    pass3["Pass 3: Distribute GROW space\namong siblings"]
    pass4["Pass 4: Compute absolute\n(x, y, w, h) positions"]
    done["All elements have\nfinal bounding rects"]

    start --> pass1 --> pass2 --> pass3 --> pass4 --> done
```

---

## 5. Styling

### 5.1 Attribute model

An element's background/border style is the `.attr` field of the third
`TUI()` argument (a `tui_style_config_t`). A text leaf's glyph style is the
second argument to `TUI_TEXT(str, attr)`. Both use the same `uint16_t`
bitfield as mcurses:

```c
/* Container background/border style */
&(tui_style_config_t){ .attr = MCURSES_ATTR_BOLD | MCURSES_FG(7) | MCURSES_BG(1) }
//                              │                    │              │
//                              │                    │              └─ BG: black
//                              │                    └─ FG: cyan
//                              └─ bold

/* Text glyph style */
TUI_TEXT("hello", MCURSES_ATTR_BOLD | MCURSES_FG(7));
```

> There is no `TUI_STYLE()` macro and no `tui_style_t` type — the style is
> the `tui_style_config_t` compound literal you pass as the third `TUI()`
> argument.

### 5.2 Attribute flags

| Flag | Bit | SGR Code | Effect |
|---|---|---|---|
| `MCURSES_ATTR_NORMAL` | `0x0000` | 0 | Reset all attributes |
| `MCURSES_ATTR_BOLD` | `0x0001` | 1 | Bold / increased intensity |
| `MCURSES_ATTR_DIM` | `0x0002` | 2 | Dim / decreased intensity |
| `MCURSES_ATTR_UNDERLINE` | `0x0004` | 4 | Underlined text |
| `MCURSES_ATTR_BLINK` | `0x0008` | 5 | Blinking text |
| `MCURSES_ATTR_REVERSE` | `0x0010` | 7 | Swap foreground / background |
| `MCURSES_ATTR_INVISIBLE` | `0x0020` | 8 | Hidden text |

### 5.3 Colour encoding

Foreground and background colours occupy bits `[8..11]` and `[12..15]` respectively:

| Macro | Value | Colour |
|---|---|---|
| `MCURSES_FG(0)` / `MCURSES_BG(0)` | 0 | Terminal default |
| `MCURSES_FG(1)` / `MCURSES_BG(1)` | 1 | Black |
| `MCURSES_FG(2)` / `MCURSES_BG(2)` | 2 | Red |
| `MCURSES_FG(3)` / `MCURSES_BG(3)` | 3 | Green |
| `MCURSES_FG(4)` / `MCURSES_BG(4)` | 4 | Yellow |
| `MCURSES_FG(5)` / `MCURSES_BG(5)` | 5 | Blue |
| `MCURSES_FG(6)` / `MCURSES_BG(6)` | 6 | Magenta |
| `MCURSES_FG(7)` / `MCURSES_BG(7)` | 7 | Cyan |
| `MCURSES_FG(8)` / `MCURSES_BG(8)` | 8 | White |

### 5.4 Border styling

Border characters inherit the element's style `.attr`. To draw a cyan border on a blue background with bold text inside:

```c
TUI(TUI_ID("box"),
    &(tui_layout_config_t){ .width  = TUI_SIZING_FIXED(40),
                            .height = TUI_SIZING_FIXED(5) },
    &(tui_style_config_t){ .attr   = MCURSES_ATTR_BOLD | MCURSES_FG(7) | MCURSES_BG(5),
                           .border = TUI_BORDER_SINGLE })
{
    TUI_TEXT("Bold cyan text on blue background", MCURSES_ATTR_BOLD | MCURSES_FG(7) | MCURSES_BG(5));
}
```

---

## 6. Scroll Buffers

### 6.1 Overview

The `tui_scrollbuf_t` provides a scrollable ring buffer of UTF-8 text lines. It is designed for elements that display streaming output — shell command results, log messages, sensor readings — where the content exceeds the visible area.

### 6.2 Allocation

The line storage lives **inside** `tui_scrollbuf_t` (no caller byte array).
Its capacity is fixed at compile time via two macros, `TUI_SCROLL_LINES` and
`TUI_SCROLL_LINE_BYTES`. Their defaults follow the RAM of the part (8):
6 lines of 42 bytes with 2 KB of RAM or less, 16 lines of 81 bytes above,
plus 3 bytes per line and 3 more for what the renderer drew (6.4).
Override them with build flags to trade SRAM for history depth:

```c
static tui_scrollbuf_t scroll;
tui_scroll_init(&scroll);             /* zero lines, view at bottom */
```

### 6.3 Writing lines

```c
/* Append a line + its attribute — oldest line is overwritten when full.
 * UTF-8-safe truncation respects multibyte boundaries. */
tui_scroll_add_line(&scroll, "$ ls -la",                     MCURSES_ATTR_BOLD);
tui_scroll_add_line(&scroll, "total 42",                     MCURSES_ATTR_NORMAL);
tui_scroll_add_line(&scroll, "-rw-r--r-- 1 user  512 main.c", MCURSES_ATTR_NORMAL);
```

`tui_scroll_add_line()` copies the NUL-terminated string into the ring and
sets the buffer's dirty flag. When the ring is full the oldest line is
silently dropped.

### 6.4 Attaching to a TUI element

Attach a scroll buffer with `TUI_SCROLL(sb, attr)` (the `attr` styles the
area's background fill). The element fills the space it is given and the
renderer draws one visible line per row:

```c
TUI(TUI_ID("output"),
    &(tui_layout_config_t){ .width  = TUI_SIZING_GROW(),
                            .height = TUI_SIZING_GROW() },
    &(tui_style_config_t){ .attr = MCURSES_ATTR_NORMAL })
{
    TUI_SCROLL(&scroll, MCURSES_ATTR_NORMAL);
}
```

The renderer calls `tui_scroll_get_line()` for each visible row within the
element's bounding rect, honouring the current scroll offset, and clears the
buffer's dirty flag once drawn.

It keeps what it drew on each row, in the buffer: a signature of the row's
text and attribute, and how many columns the text took. When only the
content changed, a row that looks as it did is left alone, and a row that
changed gets its new text and spaces only as far as the old text reached. A
line added to a log that is not full is then one row (19 bytes in
`22-tui-render`, where a full redraw of the area was 356); a log whose ring
wraps changes every row, and each costs its own text. When the area itself
moved, changed size or style, or its surroundings were redrawn, it is drawn
in full. A buffer shown in two areas at once is drawn in full each time.

### 6.5 Scrolling

```c
tui_scroll_up(&scroll);          /* scroll viewport one line into history   */
tui_scroll_down(&scroll);        /* scroll viewport one line toward newest   */
tui_scroll_to_bottom(&scroll);   /* jump to the most recent line             */
```

Each of these sets the buffer's dirty flag when the view moves, so the next
`tui_render_frame()` repaints the scroll area automatically — no manual
`tui_mark_dirty()` needed.

Scrolling back stops when the oldest line is at the top of the area. A log
with no more lines than its area has rows has no history to show, and
`tui_scroll_up()` leaves it as it is. The renderer records the height of the
area in the buffer when it draws it; until then `tui_scroll_up()` lets the
view go back as far as the oldest line, and what is drawn is clamped all the
same.

### 6.6 Memory formula

```
Total bytes ≈ TUI_SCROLL_LINES × (TUI_SCROLL_LINE_BYTES + 5) + 7
               (2 bytes per line for its attribute, 3 for what was drawn on its row)
```

| Lines | Line Bytes | Total |
|---|---|---|
| 6 | 42 | 289 bytes (the default with 2 KB of RAM) |
| 8 | 41 | ~375 bytes |
| 16 | 81 | 1,383 bytes (the default above) |
| 32 | 81 | ~2,759 bytes |

> ⚠️ **MEMORY** — On ATmega328P (2KB SRAM) keep it small: the default there is 6×42 (289 bytes). The 16×81 default of the larger parts (1,383 bytes) is for an ATmega2560 (8KB) or more.

---

## 7. Damage Tracking

### 7.1 The problem

A naive TUI renderer redraws the entire screen every frame. On a 9600-baud UART, redrawing 80×24 = 1,920 characters plus VT escape overhead takes ~200ms — visible flicker and wasted CPU time.

### 7.2 The solution: a per-frame appearance diff

`tui_compute_layout()` condenses each element's visible appearance (id,
type, position, size, style, border, and text/scroll payload) into a 16-bit
**signature** and compares it — by array position — against the previous
frame's signatures (stored in `tui_context_t.prev_sig[]`). Elements whose
signature changed (or that were marked dirty manually) get the dirty flag;
`tui_render_frame()` then draws only those and skips the rest. An unchanged
frame produces **zero** VT output.

```mermaid
flowchart LR
    layout["tui_compute_layout()"]
    sig["signature == prev?"]
    seed["mark dirty + dirty parent"]
    cascade["cascade down to descendants"]
    render["tui_render_frame()"]
    check{"element dirty?"}
    skip["Skip\n(zero VT output)"]
    draw["Draw FILL/BORDER/TEXT/scroll"]
    clear["clear dirty"]

    layout --> sig
    sig -- unchanged --> skip
    sig -- changed --> seed --> cascade --> render --> check
    check -- no --> skip
    check -- yes --> draw --> clear
```

### 7.3 What sets the dirty flag

| Action | Auto-dirty? | Notes |
|---|---|---|
| `TUI_TEXT()` with a new string pointer or length | Yes | Signature includes the text pointer + byte length. |
| `TUI_TEXT()` with modified content at the **same** pointer/length | Yes | The bytes of text in RAM are part of the signature, so a clock or a counter rewritten in one buffer redraws. Text in flash cannot change and is not read. The signature has 16 bits: two different texts may, rarely, give the same one, and that one update is then skipped until the next change. |
| `TUI_SCROLL()` after `tui_scroll_add_line()` / scrolling | Yes | The renderer treats a scroll area as dirty when its buffer's dirty flag is set, and redraws only its rows that changed. |
| Style or border attribute changed | Yes | Signature includes `style` and `border`. |
| Position or size changed (resize, reflow) | Yes | Signature includes `x, y, w, h`. |
| Manual `tui_mark_dirty(&tui, id_hash)` | Yes | Matches an element by its `TUI_ID()` hash; forces re-render. |
| First frame (no previous signatures) | Yes | Every element is treated as new. |

### 7.4 Cascading dirt

When an element changes, the diff marks its **immediate parent** dirty (so
the parent's background fill clears any cells the child vacated, e.g.
shrinking text), then cascades **down** to every descendant of a dirty
container (re-filling a container erases its children, so they must
repaint). It does **not** walk up to the root: a change is bounded to the
parent's subtree. For localized updates, nest dynamic content at least one
container below the root (a change to a direct child of the root repaints
the whole screen, since the root's fill spans it).

### 7.5 Forcing a full redraw

```c
tui_mark_all_dirty(&tui);              /* flag every element */
tui_render_frame(&tui, &rq, &scr);    /* full redraw */
```

Use after terminal resize, reconnect, or recovery from an error condition.

---

### 7.6 Optional screen diffs

Use the default `TUI_RENDER_DAMAGE` on small boards and when frames
usually stay unchanged. Choose `-DTUI_RENDER_MODE=TUI_RENDER_BUFFERED`
for a UART-limited screen with frequent small edits or overlapping
elements. Apply the flag to the sketch **and the library**. The layout
and renderer must agree on column widths. With the Arduino CLI, include
the flag in `build.extra_flags`. Use the usual declaration macros and
`tui_compute_layout()` in both modes.

The [22-tui-render example](../examples/7-text-ui/22-tui-render/22-tui-render.ino)
shows both paths. In a buffered sketch, allocate the following state
in place of the render queue. Initialize once for a 12-row, 40-column
layout and matching mcurses terminal.

```c
#include <lib/tui/tui.h>

static tui_cell_t cells[TUI_SCREEN_CELLS(12, 40)];
static tui_screen_t screen;

bool display_init(void)
{
    return tui_screen_init(&screen, cells, sizeof(cells) / sizeof(cells[0]), 12, 40);
}
```

After computing layout, call `tui_screen_step(&screen, &tui, &scr)`
once per scheduler turn. It handles at most one row. Keep the tree,
text pointers, text bytes and scroll buffers stable through the frame.
Use one writer for the terminal. The screen holds no pointers into
previous frames.

| Result | Application action |
|---|---|
| `TUI_SCREEN_MORE` | Schedule another turn and yield. |
| `TUI_SCREEN_WAIT_TX` | Let the transport drain the pipe. Resume on a TX-space notification or timer. |
| `TUI_SCREEN_DONE` | The frame is queued. The application can now change its inputs. |
| `TUI_SCREEN_ERROR` | Check dimensions, TX capacity and `scr.tx_dropped`. Repair the transport, acknowledge lost bytes by clearing the counter and start a fresh frame. |

With asynchronous TX, size the ring for at least
`33 + TUI_SCREEN_GLYPH_BYTES` bytes to fit the worst-case cursor move,
style, one glyph and the unused ring slot. Smaller rings can use a
progress-making `mcurses_set_drain()` hook. The hook runs synchronously
and adds its own latency. The example uses a blocking drain for reliable
captures. After outside edits or a terminal reset, call
`tui_screen_invalidate(&screen)` for a complete repaint. Reinitialize
with matching storage on resize.

**Storage.** The default cell stores four UTF-8 bytes and a 16-bit
attribute. One saved screen plus a scratch row costs
`(rows + 1) * cols * sizeof(tui_cell_t)`. That is 3,120 bytes at 40×12
or 12,000 bytes at 80×24, plus `tui_screen_t`. The first paint writes
every cell. Later paints send changed cells and sometimes a short ASCII
gap that costs less to resend than a cursor move.

**Idle frames.** Buffered rendering enables `TUI_SCREEN_REUSE` by default.
Between frames the scratch row holds the last layout in declaration order.
The record needs one byte plus nine bytes per element. A 40-column row
with six-byte cells fits 26 elements. Larger trees use normal row
composition. You can set `-DTUI_SCREEN_REUSE=0` across the build to
save flash. Both settings use the same cell array and step API.

When geometry and styles match, a step checks live text and scroll
lines against saved cells, including their attributes. This catches
edits through the same pointer without a dirty mark. Unchanged rows
skip composition. Overlap, clipping or a mismatch takes the regular
path through the scratch row. Keep the entire cell array private to
the renderer between calls. See the [timing and flash measurements](optimization-campaign.md#tui-04-idle-frames).

**UTF-8.** `tui_screen_width(text, bytes, in_flash)` and painting share
one bounded decoder. It stops before malformed or incomplete sequences
and terminal controls. A two-column glyph that would cross the edge is
omitted whole. The compact width rules cover common CJK and full-width
forms, Hangul syllables and pictographs in U+1F300–U+1FAFF. Box drawing
uses one column. Combining marks and variation selectors attach to the
preceding base when the entire mark fits. A leading or excess mark is
omitted. Increase `TUI_SCREEN_GLYPH_BYTES` across the build for longer
sequences. Fonts, ambiguous widths, joined emoji and complex scripts can
differ between terminals. The default renderer retains its original
one-column-per-rune behavior.

## 8. Memory Budget

### 8.1 Per-element cost

Each `tui_element_t` in the static array costs ~26 bytes. The text / scroll /
container payloads share a **union**, so they do not add up — the
container's inline layout config (the largest member) dominates:

| Field | Size | Notes |
|---|---|---|
| ID hash | 1 byte | `uint8_t` — FNV-1a hash of the `TUI_ID()` string |
| Parent / first-child / next-sibling | 3 bytes | `uint8_t` each (index links, `0xFF` = none) |
| Type + flags | 2 bytes | `uint8_t` each |
| Bounding rect (x, y, w, h) | 4 bytes | `uint8_t` each |
| Style (attr) + border + pad | 4 bytes | `uint16_t` attr, `uint8_t` border, `uint8_t` pad |
| Payload **union** | ~11 bytes | container layout config (largest) **or** text {ptr,len} **or** scroll {ptr} |
| **Total per element** | **~26 bytes** | |

### 8.2 Defaults

The sizes are build settings, and their defaults follow the RAM of the part,
so that the library sources and the sketch agree on them without flags:

| Setting | 2 KB of RAM or less (ATmega328P) | More (ATmega2560) |
|---|---|---|
| `TUI_MAX_ELEMENTS` | 12 | 48 |
| `TUI_MAX_RENDER_CMDS` | 8 | 64 |
| `TUI_SCROLL_LINES` × `TUI_SCROLL_LINE_BYTES` | 6 × 42 | 16 × 81 |
| **`tui_context_t`** | **351 bytes** | **1,359 bytes** |
| **`tui_render_queue_t`** | **94 bytes** | **710 bytes** |
| **`tui_scrollbuf_t`** | **289 bytes** | **1,383 bytes** |

`TUI_SMALL_RAM` (1 or 0) overrides which column applies. A setting has to
reach the library's `.c` files as well as the sketch, so set it for the whole
build (`build.extra_flags` in the Arduino IDE or `arduino-cli`, `build_flags`
in PlatformIO), never with a `#define` in the sketch.

**The render queue only sets how often output is drawn.**
`tui_render_frame()` draws the queue whenever it is full, so a frame looks
the same with 8 commands as with 64; the larger queue only batches more.
Code that pushes commands itself with `tui_render_push()` and flushes later
needs room for all of them: a full queue drops further pushes.

| `TUI_MAX_ELEMENTS` | Element array (×26) | + diff shadow & stack | **Context total** |
|---|---|---|---|
| 8 | 208 | ~32 | **~240 bytes** |
| 12 | 312 | ~40 | **~351 bytes** |
| 16 | 416 | ~48 | **~464 bytes** |
| 24 | 624 | ~64 | **~688 bytes** |
| 32 | 832 | ~80 | **~912 bytes** |

A render command is 11 bytes.

### 8.3 Total system RAM breakdown (ATmega328P)

[`examples/7-text-ui/22-tui-render`](../examples/7-text-ui/22-tui-render/22-tui-render.ino)
with the defaults, built by the Arduino IDE for an Uno:

| Component | Bytes | Notes |
|---|---|---|
| TX pipe buffer | 128 | UART output |
| RX pipe buffer | 16 | UART input |
| `ipc_pipe_t` × 2 | ~24 | Pipe structs |
| `mcurses_t` | ~20 | Screen instance |
| `tui_context_t` (12 elements + diff shadow) | 351 | Element array + `prev_sig` + stack |
| `tui_render_queue_t` (8 commands) | 94 | Render queue |
| Scroll buffer (6×42) | 289 | Optional |
| Core, serial driver, the sketch's own | ~545 | including the strings of its test frames, which stay in RAM: `TUI_TEXT_F` and `PSTR` would keep them in flash |
| **Total** | **1,467 bytes** | Measured: 72% of 2 KB |

> **TIP** — Keep `TUI_MAX_ELEMENTS` to the smallest value your UI needs:
> each element is 28 bytes with its diff shadow. The render queue can stay
> at 8 for anything drawn with `tui_render_frame()`.

---

## 9. Integration with Protoduino Processes

### 9.1 TUI inside a PROCESS_THREAD

This example has one UI process. Its terminal state lives in the process.
The layout and render queue live outside it because AVR process descriptors
have a 255-byte size limit. Give each additional UI its own storage.

Connect the pipes after creating `ui_proc` and before the scheduler runs
its first turn. Use a transport that can drain a complete frame or use
[buffered rendering](#76-optional-screen-diffs) for a slow output pipe.
Call `process_poll(&ui_proc.base)` when the display needs another update.

```c
#include <protoduino.h>
#include <sys/process.h>
#include <lib/tui/tui.h>

static tui_context_t tui;
static tui_render_queue_t rq;
PROCESS_DEFINE(ui, "ui", 4, mcurses_t scr;);
PROCESS_INSTANCE(ui, ui_proc);

PROCESS_THREAD(ui, ev, data)
{
    process_ui_t *self = PROCESS_SELF(ui);
    PROCESS_BEGIN();

    mcurses_init(&self->scr, PROCESS_PIPEOUT(), PROCESS_PIPEIN(), 24, 80);
    initscr_ex(&self->scr);
    tui_init(&tui, 24, 80);
    tui_render_init(&rq);

    while (1) {
        /* --- Declare layout --- */
        tui_begin_layout(&tui);
        TUI_CTX(&tui) {
            TUI(TUI_ID("root"),
                &(tui_layout_config_t){ .width  = TUI_SIZING_GROW(),
                                        .height = TUI_SIZING_GROW(),
                                        .direction = TUI_DIR_TOP_TO_BOTTOM },
                &(tui_style_config_t){ .attr = MCURSES_ATTR_NORMAL })
            {
                TUI(TUI_ID("hdr"),
                    &(tui_layout_config_t){ .width  = TUI_SIZING_GROW(),
                                            .height = TUI_SIZING_FIXED(1) },
                    &(tui_style_config_t){ .attr = MCURSES_ATTR_REVERSE })
                {
                    TUI_TEXT("  Protoduino", MCURSES_ATTR_REVERSE);
                }

                TUI(TUI_ID("body"),
                    &(tui_layout_config_t){ .width  = TUI_SIZING_GROW(),
                                            .height = TUI_SIZING_GROW() },
                    &(tui_style_config_t){ .attr = MCURSES_ATTR_NORMAL })
                {
                    TUI_TEXT("Hello from a process thread!", MCURSES_ATTR_NORMAL);
                }
            }
        }
        tui_end_layout(&tui);

        /* --- Layout + render --- */
        tui_compute_layout(&tui);
        tui_render_frame(&tui, &rq, &self->scr);
        PROCESS_WAIT_EVENT_UNTIL(ev == PROCESS_EVENT_POLL);
    }

    PROCESS_END();
}
```

### 9.2 Input handling

Handle keyboard input inside the same process loop:

```c
while (PROCESS_PIPE_AVAILABLE()) {
    uint8_t key;
    size_t  n;
    PROCESS_PIPE_READ(&key, 1, &n);
    if (n == 0) break;

    switch (key) {
        case 'q': PROCESS_EXIT(); break;
        case 'j': tui_scroll_down(&scroll); break;  /* sets the buffer dirty */
        case 'k': tui_scroll_up(&scroll);   break;  /* sets the buffer dirty */
    }
}
```

> Scroll navigation already marks the scroll buffer dirty, so the next
> `tui_render_frame()` repaints the scroll area — no `tui_mark_dirty()`
> needed. Use `tui_mark_dirty(&tui, TUI_ID("name"))` only to force a
> repaint after changing a text leaf's content in place.

### 9.3 Cooperative rendering pattern

For UIs that update at a fixed rate (e.g., sensor display), use a timer event instead of continuous polling:

```c
while (1) {
    PROCESS_WAIT_EVENT();

    if (ev == PROCESS_EVENT_POLL) {
        /* Input arrived — handle keys */
        handle_input(self);
    }

    /* Always re-declare and re-render (damage tracking
       ensures only changes produce output) */
    declare_layout(&tui);
    tui_compute_layout(&tui);
    tui_render_frame(&tui, &rq, &self->scr);
}
```

> Each frame reuses the same layout array. Damage tracking limits how
> much the renderer sends to the terminal. Layout work still depends
> on the number of elements.

---

## 10. API Reference

### Core types

| Type | Description |
|---|---|
| `tui_context_t` | Root TUI context. Holds the element array, build stack, screen dimensions, and the damage-diff shadow. |
| `tui_element_t` | A single UI element: tree links, type/flags, bounding rect, style/border, and a payload union (text / scroll / container layout). |
| `tui_layout_config_t` | Layout parameters: `width`, `height` (`tui_size_t`), `direction`, `padding` (uniform `uint8_t`), `gap`. |
| `tui_style_config_t` | Element style: `attr` (`uint16_t`) + `border` (`uint8_t`, `tui_border_style_t`). |
| `tui_size_t` | One axis's sizing descriptor (mode + value/min/max); build with the `TUI_SIZING_*` macros. |
| `tui_render_queue_t` | Caller-allocated render-command queue and clip state for one frame. |
| `tui_scrollbuf_t` | Scrollable UTF-8 line ring buffer (fixed compile-time capacity). |
| `tui_border_style_t` | Border style enum: `TUI_BORDER_NONE`, `_SINGLE`, `_DOUBLE`, `_ROUND`. |

### Lifecycle functions

| Function | Description |
|---|---|
| `tui_init(ctx, rows, cols)` | Initialise TUI context for given screen dimensions. |
| `tui_render_init(rq)` | Initialise/reset the render queue. |
| `tui_scroll_init(sb)` | Initialise a scroll buffer (capacity fixed by `TUI_SCROLL_LINES` / `TUI_SCROLL_LINE_BYTES`). |

### Layout declaration

| Function / Macro | Description |
|---|---|
| `tui_begin_layout(ctx)` | Open a new layout frame (resets the element counter and build stack). |
| `tui_end_layout(ctx)` | Close the frame. (Damage is computed later in `tui_compute_layout`.) |
| `TUI_CTX(ctx) { ... }` | Bind the context for the `TUI()`/`TUI_TEXT()`/`TUI_SCROLL()` macros. |
| `TUI(id, layout_ptr, style_ptr) { ... }` | Declare a container element. Pass `&(tui_layout_config_t){...}` and `&(tui_style_config_t){...}` (or `NULL`). Children go inside the braces. |
| `TUI_TEXT(str, attr)` | Add a UTF-8 text leaf with glyph attribute `attr`. |
| `TUI_TEXT_P(str_P, attr)` | The same for a UTF-8 string in flash (`PROGMEM`). |
| `TUI_TEXT_F("literal", attr)` | The same for a string literal that stays in flash: `TUI_TEXT_P(PSTR("literal"), attr)`. |
| `TUI_SCROLL(sb, attr)` | Add a scroll-area leaf bound to scroll buffer `sb`; `attr` styles the background fill. |
| `TUI_ID(str)` | Compile-time string ID for an element (FNV-1a, hashed to `uint8_t`). |

> There is no `TUI_LAYOUT()` / `TUI_STYLE()` macro and no `TUI_BEGIN` / `TUI_END`. Build configs as compound literals; use `tui_begin_layout`/`tui_end_layout` + `TUI_CTX`.

### Sizing macros (build a `tui_size_t`)

| Macro | Description |
|---|---|
| `TUI_SIZING_FIXED(n)` | Fixed size of `n` cells. |
| `TUI_SIZING_GROW()` | Grow to fill remaining space (no minimum). |
| `TUI_SIZING_GROW_MIN(min)` | Grow to fill, but never below `min` cells. |
| `TUI_SIZING_FIT()` | Shrink to content size (no maximum). |
| `TUI_SIZING_FIT_MAX(max)` | Shrink to content, capped at `max` cells. |
| `TUI_SIZING_PERCENT(pct)` | Percentage of parent inner dimension (1–100). |

### Layout computation & dirty tracking

| Function | Description |
|---|---|
| `tui_compute_layout(ctx)` | Resolve all element sizes/positions, then run the damage diff. Call after `tui_end_layout()`. |
| `tui_mark_dirty(ctx, id_hash)` | Force-dirty the element whose `TUI_ID()` hash matches `id_hash`. |
| `tui_mark_all_dirty(ctx)` | Mark all visible elements dirty (forces full redraw). |

### Queries (after `tui_compute_layout`)

| Function | Description |
|---|---|
| `tui_find(ctx, id_hash)` | Index of the first element with that `TUI_ID()` hash, or `TUI_INDEX_NONE`. |
| `tui_get_rect(ctx, id_hash, &rect)` | Where the element was laid out, as a `tui_rect_t` {x, y, w, h}; false when there is no such element. |
| `tui_element_count(ctx)` | Number of elements declared in the current frame. |
| `tui_is_inside(ctx, idx, ancestor_idx)` | True when element `idx` lies inside `ancestor_idx` (or is it). |

IDs are 8-bit hashes, so two names can share one; give elements you look up
names that do not collide, and the first match counts.

### Rendering

| Function | Description |
|---|---|
| `tui_render_frame(ctx, rq, scr)` | Walk the tree and render only dirty elements (FILL/BORDER/TEXT/scroll) to the mcurses screen; clears dirty flags. |
| `tui_render_element(ctx, rq, scr, id_hash)` | Draw one element and everything inside it now, dirty or not; the rest of the tree and its dirty flags are left alone. For a region overwritten from outside the TUI. False when there is no such element. |
| `tui_render_push(rq, cmd)` | Low-level: append one render command (manual command building). |
| `tui_render_flush(rq, scr)` | Low-level: drain the command queue to mcurses and `refresh_ex`. |

### Scroll buffer operations

| Function | Description |
|---|---|
| `tui_scroll_add_line(sb, str, attr)` | Append a UTF-8 line + attribute (UTF-8-safe truncation; drops oldest when full). |
| `tui_scroll_get_line(sb, viewport_idx, viewport_h)` | Pointer to the visible line at `viewport_idx` (0 = top), or `NULL`. |
| `tui_scroll_get_attr(sb, viewport_idx, viewport_h)` | Attribute for that visible line. |
| `tui_scroll_visible_count(sb, viewport_h)` | Number of lines currently visible. |
| `tui_scroll_up(sb)` / `tui_scroll_down(sb)` | Move viewport one line into / out of history. |
| `tui_scroll_to_bottom(sb)` | Jump to the most recent line. |
| `tui_scroll_clear(sb)` | Clear all lines and reset the viewport. |

### Output

Everything the renderer sends goes through mcurses, box-drawing glyphs
included: a full TX pipe is drained through the hook of `mcurses_set_drain()`,
or what could not be sent is counted in `tx_dropped`, never lost silently.
mcurses tracks the cursor, so a row of border or text costs one cursor move,
not one per character. The example frame of `22-tui-render` (12 × 40, a
bordered body) is 1,943 bytes; with a cursor move per border glyph it was
2,512.

`bash tools/test_tui.sh` runs host checks and AVR captures.
`bash tools/test_tui.sh avr rp2` also compares RP2040 and RP2350 with
the Pico SDK and an [updated Protosim](optimization-campaign.md#rp2350-terminal-rendering).
The suite compares all eleven screens and their attributes to full redraws,
enforces UART byte budgets, runs `25-tui-robust` and times both renderers.
Use `SANITIZE=1 bash tools/test_tui.sh host` for the host checks alone.

---

*Protoduino TUI Library · Developer Reference · Damage Tracking and Optional Screen Diffs*

## Editable cells and pointer input

[29-tui-canvas](../examples/7-text-ui/29-tui-canvas/29-tui-canvas.ino)
renders three rows and simulates a click on two overlapping controls.
Build the whole sketch with `-DTUI_RENDER_MODE=TUI_RENDER_BUFFERED
-DTUI_MAX_ELEMENTS=4 -DTUI_CONF_CANVAS=1 -DTUI_CONF_MOUSE=1`.
The original layout renderer remains the default.

### Choose a terminal width policy

The default `TUI_SCREEN_WIDTH_PROFILE=TUI_WIDTH_SCALAR` is unchanged.
For common emoji joined with U+200D, skin tones, keycaps and flags,
select `TUI_WIDTH_KONSOLE` or `TUI_WIDTH_VTE`. These profiles follow
[observed cursor advances](tui-roadmap.md#05-to-07-terminal-canvas-and-pointer-checks)
on two terminal engines. They cover a bounded subset of grapheme sequences.
They do not implement full Unicode segmentation. Each cell has
`TUI_SCREEN_GLYPH_BYTES` bytes of storage, default four. Use 12 for the
example's developer emoji or 28 for the family fixture. An overlong
group becomes a one-column question mark in the optional profiles.
An incomplete UTF-8 scalar or a glyph wider than the remaining space
ends the span. Apply the same flags across all translation units.

### Edit and present a canvas

Enable `TUI_CONF_CANVAS` and give `tui_canvas_init` a separate
`rows × cols` array of `tui_cell_t`. The usual `tui_screen_t` still owns
its shadow and scratch row. `tui_canvas_clear` fills with styled spaces.
`tui_canvas_line` draws between inclusive endpoints with a printable
ASCII pen and refuses out-of-bounds endpoints. `tui_canvas_text` accepts
bounded RAM or flash spans and returns columns written. Overwriting one
half of a wide glyph clears its other half. `tui_canvas_scroll` moves
complete rows up for positive distances and down for negative ones.

Call `tui_canvas_step` once per turn until `TUI_SCREEN_DONE`. For
`TUI_SCREEN_WAIT_TX` resume after the pipe drains. Keep the canvas stable
during a frame. Finish the frame or invalidate the screen before switching
between a canvas and the declarative layout. Full-grid clear and scroll
are synchronous. Limit the editable grid to a size that fits your turn
budget. A 40×12 grid of six-byte cells adds 2880 bytes plus its descriptor.

### Mouse input

`TUI_CONF_MOUSE=1` also works with damage rendering. Use
`tui_mouse_reporting(tx, true, drag)` between frames and pass false when
leaving. Reserve 16 free bytes or retry later. The helper enables
[xterm SGR 1006](https://invisible-island.net/xterm/ctlseqs/ctlseqs.html)
and normal or button-motion tracking. In the ANSI parser's `on_csi`
callback, pass the descriptor to `tui_mouse_decode` before key handling.
Read the zero-based coordinates, raw button and modifier bits in `code`,
and `released`. Unrecognized reports leave the destination untouched.

Use `tui_hit_test(ctx, x, y)` to return the last visible focusable element
covering the cell, or `TUI_INDEX_NONE`. For frequent lookups, fill a
caller-owned table with `tui_hit_row` once per row after each layout
change. Validate coordinates before indexing. The table costs one byte
per cell. Neither method adds fields to keyboard-only layouts.
