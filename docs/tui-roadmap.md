# TUI rendering campaign

## Router

[Optimization order 09](optimization-campaign.md#09-optional-screen-diffs)
delivered optional screen diffs. The [public API](tui.md#76-optional-screen-diffs)
uses `tui_screen_t`, a saved screen and one scratch row. The original
`vt_screen_t` design below describes a larger, independently editable
terminal. Its proposed APIs and cost estimates remain design notes.

Orders **01–04** passed their host and simulator checks. [Order 04](optimization-campaign.md#tui-04-idle-frames)
reduced an unchanged buffered frame to 504 simulated µs on ATmega2560,
59 on RP2040 and 38 on RP2350. All three still sent zero bytes.
[Orders 05–07](#05-to-07-terminal-canvas-and-pointer-checks) passed the terminal,
host and simulator checks. [Order 08](optimization-campaign.md#10-board-and-uart-comparison)
checks the chip and clock, measures concurrent UTF-8 scans separately
from rendering and compares [eleven recordings](optimization-campaign.md#capture-a-board).
The [AVR compiler checks](optimization-campaign.md#10a-avr-sketch-compatibility)
cover the benchmark, UART probe and TUI guide with AVR GCC 7.3 and 15.3.
Physical UART captures are still needed.
See [section 7](#7-compatibility) for the application interface.

---

## Table of Contents

1. [Overview](#1-overview)
2. [vt_screen Buffer](#2-vt_screen-buffer)
3. [Diff Rendering](#3-diff-rendering)
4. [Memory Requirements](#4-memory-requirements)
5. [Implementation Tasks](#5-implementation-tasks)
6. [Target Hardware](#6-target-hardware)
7. [Compatibility](#7-compatibility)

---

## 1. Overview

Option B is the default damage-tracked pipeline. Option C now has a
row-based implementation. Sections 1–4 preserve the initial estimates
and design for a full virtual terminal, including features outside the
implemented subset.

> **Where Option B stands.** Part of what Option C would bring, Option B now
> does without a screen buffer. Measured on the 12 × 40 screen of
> `examples/7-text-ui/22-tui-render` (`tools/test_tui.sh`):
>
> | Frame | Option B | Everything redrawn |
> |---|---|---|
> | first frame | 1,943 bytes | 1,943 |
> | nothing changed | 0 | 1,928 |
> | status bar changed | 53 | 1,927 |
> | one line added to a log | 19 | 1,942 |
> | the log's ring wraps, every row moves | 126 | 2,021 |
> | scrolled back in a log that fits its area (no history to show) | 0 | 2,021 |
> | text rewritten in place | 65 | 1,899 |
>
> Border runs cost one cursor move per row, and a scroll area redraws only
> the rows that changed. What Option C still adds is mostly the first frame
> (no overdraw where a container's fill is drawn over by its children), wide
> characters and hit testing. Measure a UI against these numbers before
> spending RAM on a screen buffer.

### Option B vs Option C

| Aspect | Option B | Original Option C proposal |
|---|---|---|
| **Rendering model** | Element-level dirty flags. Renderer redraws entire elements via mcurses calls. | Per-cell dirty flags. Renderer diffs the virtual screen against previous state and emits minimal VT sequences. |
| **Granularity** | Element (a whole header bar, body panel, etc.) | Single character cell |
| **Overdraw** | Possible when elements overlap or share borders | Zero overdraw — each cell is written at most once per frame |
| **Double-width chars** | One column per rune | Tracked in cell buffer — correct cursor positioning for CJK |
| **Hit testing** | Requires walking element tree | Direct lookup: `screen[y][x]` → element ID |
| **RAM cost** | ~26 bytes per element (small) | ~7 bytes per cell × 80×24 = 13,440 bytes (large) |
| **Best for** | AVR (2–8KB SRAM), simple UIs | Parts with RAM to spare, complex UIs, mouse support; an ATmega2560 at small screen sizes (4.3) |

### What Option C adds on top of Option B

```mermaid
flowchart LR
    subgraph "Option B (current)"
        layout["tui_layout"]
        render["tui_render\n(element dirty)"]
        mcurses["mcurses"]
    end

    subgraph "Original Option C proposal"
        layout2["tui_layout"]
        compose["tui_compose\n(write to vt_screen)"]
        screen["vt_screen_t\n(UTF-8 cell buffer)"]
        diff["tui_diff_flush\n(cell dirty scan)"]
        mcurses2["mcurses"]
    end

    layout --> render --> mcurses
    layout2 --> compose --> screen --> diff --> mcurses2
```

The key insight: Option C inserts a **virtual screen buffer** (`vt_screen_t`) between layout and terminal output. Instead of directly emitting VT sequences for dirty elements, the renderer writes to the screen buffer. A separate diff engine then compares the buffer against the previous frame and emits only the changed cells.

---

## 2. vt_screen Buffer

### 2.1 Cell structure

Each screen position is represented by a `vt_cell_t` struct that stores UTF-8 bytes directly — no intermediate rune conversion:

```c
typedef struct vt_cell {
    uint8_t  utf8[4];    /* UTF-8 encoded character (1–4 bytes)    */
    uint8_t  len  : 3;   /* Number of valid bytes in utf8[] (0–4)  */
    uint8_t  dirty: 1;   /* Cell has changed since last flush      */
    uint8_t  wide : 1;   /* This cell is the left half of a        */
                          /* double-width character                 */
    uint8_t  cont : 1;   /* Continuation: right half of wide char  */
    uint8_t  _pad : 2;   /* Reserved                               */
    uint16_t attr;        /* MCURSES_ATTR_* | MCURSES_FG | BG      */
} vt_cell_t;
```

| Field | Size | Purpose |
|---|---|---|
| `utf8[4]` | 4 bytes | Raw UTF-8 bytes. Supports full BMP + supplementary planes. |
| `len` | 3 bits | Byte count (0 = empty/space, 1–4 = valid UTF-8). |
| `dirty` | 1 bit | Set when cell content or attr changes. Cleared after flush. |
| `wide` | 1 bit | Set on the left cell of a double-width CJK character. |
| `cont` | 1 bit | Set on the right cell (continuation) of a wide char. |
| `attr` | 2 bytes | Same attribute encoding as mcurses (SGR + FG/BG). |

**Total: 7 bytes per cell.**

### 2.2 Screen structure

```c
typedef struct vt_screen {
    vt_cell_t *cells;    /* Flat array: cells[y * cols + x]        */
    uint8_t    rows;     /* Screen height                          */
    uint8_t    cols;     /* Screen width                           */
    uint8_t    curs_y;   /* Virtual cursor row                     */
    uint8_t    curs_x;   /* Virtual cursor column                  */
    uint16_t   dirty_count; /* Number of dirty cells (optimisation) */
} vt_screen_t;
```

The cell array is **caller-allocated** (zero malloc):

```c
#define SCR_ROWS 24
#define SCR_COLS 80
static vt_cell_t screen_cells[SCR_ROWS * SCR_COLS];
static vt_screen_t vscreen;

vt_screen_init(&vscreen, screen_cells, SCR_ROWS, SCR_COLS);
```

### 2.3 Cell operations

| Operation | Description |
|---|---|
| `vt_screen_put_char(scr, y, x, utf8, len, attr)` | Write a character to cell `(y,x)`. Sets dirty if changed. |
| `vt_screen_put_str(scr, y, x, str, max_cols, attr)` | Write UTF-8 string starting at `(y,x)`, measuring display width. Returns columns consumed. |
| `vt_screen_clear(scr, attr)` | Fill all cells with space + given attr. Marks all dirty. |
| `vt_screen_clear_rect(scr, y, x, h, w, attr)` | Clear a rectangular region. |
| `vt_screen_scroll_up(scr, top, bot, n)` | Scroll rows `[top..bot]` up by `n` lines. New lines cleared. |
| `vt_screen_scroll_down(scr, top, bot, n)` | Scroll rows `[top..bot]` down by `n` lines. |
| `vt_screen_hline(scr, y, x, w, ch, attr)` | Draw horizontal line (border helper). |
| `vt_screen_vline(scr, y, x, h, ch, attr)` | Draw vertical line (border helper). |

---

## 3. Diff Rendering

### 3.1 Algorithm

The diff flush engine scans the cell buffer for dirty cells and coalesces adjacent dirty cells on the same row into runs. Each run produces one cursor-move + one string-output VT sequence:

```mermaid
flowchart TD
    start["vt_screen_flush(scr, mcurses)"]
    check_count{"dirty_count == 0?"}
    done["return (no output)"]
    scan["Scan rows 0..rows-1"]
    row["For each row: find dirty runs"]
    run["Dirty run: cells[y][x0..x1]"]
    move["move_ex(scr, y, x0)"]
    attr_check{"attr changed?"}
    attr_set["attrset_ex(scr, attr)"]
    emit["Write UTF-8 bytes for run"]
    clear_dirty["Clear dirty flags\ndirty_count -= run_length"]
    next{"More runs\nor rows?"}

    start --> check_count
    check_count -- yes --> done
    check_count -- no --> scan --> row --> run
    run --> move --> attr_check
    attr_check -- yes --> attr_set --> emit
    attr_check -- no --> emit
    emit --> clear_dirty --> next
    next -- yes --> row
    next -- no --> done
```

### 3.2 Run coalescing

Instead of emitting one `move + addch` per dirty cell, the diff engine merges consecutive dirty cells on the same row into a single output run. This dramatically reduces VT overhead:

**Without coalescing** (naive):
```
ESC[1;1H  a  ESC[1;2H  b  ESC[1;3H  c  ESC[1;4H  d
  ↑ 7 bytes  ↑ 7 bytes  ↑ 7 bytes  ↑ 7 bytes = 28 bytes
```

**With coalescing**:
```
ESC[1;1H  abcd
  ↑ 7 bytes + 4 data bytes = 11 bytes  (61% reduction)
```

### 3.3 Attribute-break handling

Within a coalesced run, if the attribute changes between cells, the engine inserts an `attrset` call at the boundary:

```
ESC[1;1H ESC[1m ab ESC[7m cd ESC[0m
          ↑ bold    ↑ reverse
```

This is still much more efficient than per-cell rendering because the cursor-move overhead is paid only once per run.

---

## 4. Memory Requirements

### 4.1 vt_screen buffer

```
Cell size   = 7 bytes
80 × 24     = 1,920 cells
Buffer      = 1,920 × 7 = 13,440 bytes
```

### 4.2 Total system budget (Option C)

| Component | Bytes | Notes |
|---|---|---|
| `vt_cell_t` array | 13,440 | 80×24 screen |
| `vt_screen_t` struct | 8 | Screen metadata |
| `tui_context_t` + elements (16) | 456 | Same as Option B |
| TX pipe buffer | 256 | Larger for buffered output |
| RX pipe buffer | 32 | Input |
| `ipc_pipe_t` × 2 | 24 | Pipe structs |
| `mcurses_t` | 20 | Screen instance |
| `tui_render_queue_t` | 24 | Render state |
| Process / scheduler | 100 | Scheduler overhead |
| Stack + locals | 200 | Estimated |
| **Total** | **~14,560 bytes** | |

With scroll buffer (16×80): **~15,840 bytes**

> These figures estimate the original seven-byte design. The implemented
> six-byte cells with a scratch row need 12,000 bytes for 80×24. The
> [measured comparison](optimization-campaign.md#09-optional-screen-diffs)
> includes the rest of the firmware for a 40×12 screen.

### 4.3 Smaller screen sizes

For boards with limited RAM, reduce screen dimensions:

| Screen Size | Cell Count | Buffer Size | Total System |
|---|---|---|---|
| 40 × 12 | 480 | 3,360 bytes | ~4,500 bytes |
| 60 × 16 | 960 | 6,720 bytes | ~7,800 bytes |
| 80 × 24 | 1,920 | 13,440 bytes | ~14,600 bytes |
| 80 × 40 | 3,200 | 22,400 bytes | ~23,500 bytes |
| 120 × 40 | 4,800 | 33,600 bytes | ~34,800 bytes |

**A compact cell for AVR.** A 16-bit character (the Basic Multilingual
Plane, which is what `rune16` covers), an 8-bit attribute index and a byte of
flags (dirty, wide, continuation) make a cell of 4 bytes instead of 7:

| Screen Size | Buffer, 4-byte cells | On an ATmega2560 (8 KB) |
|---|---|---|
| 40 × 12 | 1,920 bytes | Fits: `22-tui-render` uses about 4 KB with the Option B buffers |
| 60 × 16 | 3,840 bytes | Only with the Option B buffers shrunk: the render queue (710 bytes) is not needed in buffered mode, and the Mega's 48-element default is more than most UIs need |
| 80 × 24 | 7,680 bytes | Does not fit |

---

## 5. Implementation Tasks

| Order | Depends on | Status | Acceptance gate |
|---|---|---|---|
| 01 | Optimization 01, 06 | Verified in simulation | Compose text, borders, backgrounds and scroll rows into caller-owned storage. Verify all eleven frames against full redraws on ATmega2560, RP2040 and RP2350. Preserve the Uno default. |
| 02 | 01 | Verified on host | Check wide cells, clipped and malformed UTF-8, bounded combining marks, style changes and overlap. Resume from a full ring and recover from a failed drain. |
| 03 | 01–02 | Verified in simulation | Measure flash, static RAM, bytes per frame and longest render step. Compare both modes on a 40×12 screen. |
| 04 | 03 | Verified in simulation | [Reduce idle time](optimization-campaign.md#tui-04-idle-frames). Check moved and removed elements, in-place UTF-8 edits and scroll contents. Retain the single-row budget and measure the longest step. |
| 05 | 02 | Verified with Konsole and VTE | Evaluate extended grapheme sequences with terminal-specific widths and bounded storage. Test clipping and cursor positions on real terminals. |
| 06 | 02 | Verified in simulation | Evaluate an independent cell-editing API for clear, line drawing and scroll operations. Measure extra RAM against the scratch-row design. |
| 07 | 06 | Verified in simulation | Add optional SGR 1006 mouse reporting and hit testing. Compare a cell-to-element table with layout traversal. Charge no RAM to keyboard-only builds. |
| 08 | 03 | Simulated, board open | Compare [the UART reference](optimization-campaign.md#10-board-and-uart-comparison) against boards and UART captures at 9,600, 115,200 and 1,000,000 baud. Include scheduler latency under back-pressure. |

The row compositor compares final cells directly, which prevents a parent
fill followed by a child repaint from generating spurious changes. It
keeps one saved copy and a row under construction. Between frames the
scratch row can hold the layout. The renderer can then check live bytes
directly against the saved cells. No per-cell dirty bits are needed.

## 6. Target Hardware

### 6.1 Measured configurations

| Board | Mode | 40×12 demo static RAM |
|---|---|---:|
| Uno, ATmega328P | Damage | 1,443 B |
| Mega, ATmega2560 | Damage / buffered | 4,161 / 6,607 B |
| Pico, RP2040 | Damage / buffered | 5,896 / 7,996 B |
| Pico 2, RP2350 | Damage / buffered | 5,540 / 7,640 B |

These are complete linked examples. Leave room for the stack and for
application state. A 60×16 buffer alone needs 6,120 bytes, so it leaves
little space for a Mega application. SAMD21, STM32 and ESP32 ports are
outside these measurements.

### 6.2 Not suitable for the 40×12 buffered demo

| Board | MCU | RAM | Reason |
|---|---|---|---|
| Arduino Uno | ATmega328P | 2KB | Far too small. Use Option B. |
| Arduino Nano (classic) | ATmega328P | 2KB | Same as Uno. |
| ATtiny85 | ATtiny85 | 512B | Not a TUI target at all. |
| Arduino Nano Every | ATmega4809 | 6KB | A megaAVR 0-series part: protoduino's AVR drivers and simavr do not support it. |

---

## 7. Compatibility

### 7.1 Same TUI declaration API

The user-facing declaration API (`tui_begin_layout`, `TUI_CTX`, `TUI()`,
`TUI_TEXT`, `TUI_SCROLL`, `tui_end_layout`, `tui_compute_layout()`) remains
**identical** between Option B and Option C — it is the real API the
shipped headers and `docs/tui.md` describe. Only the render backend changes:

```c
/* This code works with BOTH Option B and Option C */
tui_begin_layout(&tui);
TUI_CTX(&tui) {
    TUI(TUI_ID("root"),
        &(tui_layout_config_t){ .direction = TUI_DIR_TOP_TO_BOTTOM,
                                .width  = TUI_SIZING_GROW(),
                                .height = TUI_SIZING_GROW() },
        &(tui_style_config_t){ .attr = MCURSES_ATTR_NORMAL })
    {
        TUI(TUI_ID("header"), &(tui_layout_config_t){ .height = TUI_SIZING_FIXED(1) }, NULL)
            { TUI_TEXT("Hello", MCURSES_ATTR_NORMAL); }
        TUI(TUI_ID("body"),   &(tui_layout_config_t){ .height = TUI_SIZING_GROW() },   NULL)
            { TUI_TEXT("World", MCURSES_ATTR_NORMAL); }
    }
}
tui_end_layout(&tui);

tui_compute_layout(&tui);

#if TUI_RENDER_MODE == TUI_RENDER_DAMAGE
    tui_render_frame(&tui, &rq, &scr);
#else
    /* First row. Resume with the same arguments on later turns. */
    tui_screen_result_t result = tui_screen_step(&screen, &tui, &scr);
#endif
```

### 7.2 Compile-time selection

Apply `-DTUI_RENDER_MODE=TUI_RENDER_BUFFERED` across the build, allocate
`TUI_SCREEN_CELLS(rows, cols)` entries of type `tui_cell_t` and initialize
`screen` with `tui_screen_init`. Use the [return values](tui.md#76-optional-screen-diffs)
to schedule further work. Keep the current frame stable until completion.
The [working example](../examples/7-text-ui/22-tui-render/22-tui-render.ino)
shows both builds.

Removing that flag restores the damage renderer's original sizing rules.
Use the normal render queue and `tui_render_frame` in that build. Runtime
mode switching and independent cell editing remain outside the API.

## 05 to 07 terminal canvas and pointer checks

`bash tools/test_terminal_width.sh` runs Konsole and VTE on temporary
X displays. Cursor reports and VTE widget positions check the actual
[canvas output](tui.md#editable-cells-and-pointer-input) at clipping
boundaries. Both measured one column for a decomposed é and two for 界
and 🇳🇱. Konsole advanced two columns each for 👩‍💻, 👍🏽, ❤️, 1️⃣ and
👨‍👩‍👧‍👦. VTE 0.84 measured 4, 4, 1, 1 and 8 respectively.

`bash tools/test_tui.sh host avr rp2` checks the three policies at four
and 28 bytes per glyph, mouse input through the ANSI parser, a full
output ring, both scroll directions and unchanged-frame behavior. The
existing eleven-frame comparisons and 19 Uno checks pass. The unchanged
40×12 frame remains at 504 / 59 / 38 µs on Mega / RP2040 / RP2350.

`bash tools/test_canvas.sh atmega328p atmega2560 rp2040 rp2350` compares
the 10×3 example with four layout slots. Each entry is flash bytes /
static RAM bytes / longest observed row step in µs. The canvas builds
replace declarative painting, which allows the linker to omit that path.
The last two columns include mouse support with direct traversal and
12 bytes per glyph. The other builds use four bytes per glyph.

| Target | Layout | Canvas | With mouse | With hit table | Konsole | VTE |
|---|---:|---:|---:|---:|---:|---:|
| ATmega328P | 7888 / 677 / 656 | 6364 / 825 / 540 | 6682 / 834 / 532 | 6790 / 864 / 536 | 7006 / 1406 / 644 | 6914 / 1406 / 644 |
| ATmega2560 | 8116 / 677 / 664 | 6690 / 825 / 548 | 7008 / 834 / 544 | 7116 / 864 / 544 | 7332 / 1406 / 652 | 7240 / 1406 / 656 |
| RP2040 | 17900 / 2100 / 71 | 15104 / 2288 / 57 | 15696 / 2296 / 57 | 15808 / 2328 / 57 | 16316 / 2856 / 72 | 16252 / 2856 / 72 |
| RP2350 | 16540 / 1736 / 39 | 14048 / 1924 / 33 | 14552 / 1932 / 33 | 14616 / 1964 / 33 | 15212 / 2492 / 37 | 15004 / 2492 / 37 |

For 128 lookups including result checks, direct traversal / table
lookup took 2472 / 1988 µs on Uno, 2508 / 2016 on Mega, 122 / 54 on
RP2040 and 71 / 22 on RP2350. Table setup added 40, 40, 4 and 3 µs
respectively. Keep traversal for occasional clicks or changing layouts.
