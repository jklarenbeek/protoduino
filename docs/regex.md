# UTF-8 regular expressions

Enable `-DREGEX_CONF_ENABLED=1` across the build. Include
[regex.h](../src/lib/text/regex/regex.h) for matching, and
[mod/regex.h](../src/mod/regex.h) only when a process will read a pipe.
The matcher works without a scheduler. There is no heap allocation,
recursive descent or recursive backtracking.

## Two ways to supply a pattern

For fixed patterns, run the [host compiler](../tools/regexc) from the
repository root and include the generated header in the sketch.

```sh
tools/regexc temperature '^T=-?[0-9]+°C$' > temperature.h
```

```c
#include <lib/text/regex/regex.h>
#include "temperature.h"

static regex_t m;
static REGEX_WORKSPACE(work, temperature_states);

static regex_status_t validate(const void *text, size_t length)
{
    regex_program_t program;
    regex_status_t s = regex_open_P(&program, temperature);
    if (s != REGEX_OK) return s;
    s = regex_init(&m, &program, work, sizeof(work), 0);
    if (s != REGEX_OK) return s;
    return regex_match(&m, text, length);
}
```

For repeated use, open and initialize once. `regex_match` resets the stream
on each call. `regex_open_P` takes an array and selects near or far flash
reads on AVR. On RP it uses the memory-mapped array. `regex_open` takes a
pointer and a byte count for an existing program in RAM.

For runtime patterns, enable `REGEX_CONF_COMPILE`. Replace the open call
with the following code inside the function.

```c
static regex_compiler_t compiler;
static uint8_t bytes[128];
const char pattern[] = "^T=-?[0-9]+°C$";
regex_status_t s = regex_compile(&compiler, &program, bytes, sizeof(bytes),
                                 pattern, sizeof(pattern) - 1, 0);
```

`compiler.error_offset` gives the byte position of a failing token.
Compilation and program validation are synchronous. Keep patterns short
when compiling in a cooperative process. Reuse the compiler after it
returns. Keep the program bytes immutable and alive while in use. For
variable patterns, size the workspace for the largest program you accept.
A compiled program can be shared. Give each concurrent stream its own
`regex_t` and workspace, owned by one core.

Both paths use the same [compiler](../src/lib/text/regex/compile.c),
[program validator](../src/lib/text/regex/program.c) and ordered
[Thompson NFA](../src/lib/text/regex/execute.c). Generating a header
removes parsing work from the device. It still runs the NFA.

## Matching rules

- Supply UTF-8 bytes and explicit byte lengths. The C API accepts embedded
  U+0000. A dot consumes one Unicode scalar, including LF. `😀` takes one dot,
  `e` followed by U+0301 takes two. There is no normalization.
- By default the entire record must match. Pass `REGEX_SEARCH` to
  `regex_init` for a leftmost search. Earlier alternatives take precedence,
  and `?`, `*` and `+` are greedy. `^` and `$` refer to the record boundaries.
- Use literals, escaped punctuation, `\n`, `\r`, `\t`, grouping, `|`,
  `[a-z]`, `[^0-9]` and explicit scalar ranges such as `[😀-🙏]`.
  Counted or lazy repeats, backreferences and lookaround are outside this dialect.
- Plain parentheses group by default. To save groups, select a positive
  `REGEX_CONF_CAPTURES` and compile with `REGEX_CAPTURE` or `tools/regexc --capture`.
  `(?:...)` always groups without capturing. With spans enabled, read
  `regex_span(&m, group, &span)` after a match and before reset. Group zero
  is the whole match. Unmatched groups return false.
- Spans are half-open UTF-8 **byte** offsets. In `😀éé!` the capture
  `(é+)` starts at byte 4 and ends at byte 8. Offsets remain useful for
  indexing the original buffer. A pipe may already have reused those bytes.
- `REGEX_INVALID_UTF8` includes overlong encodings, surrogates, out-of-range
  scalars and unfinished sequences at end of record. Even a successful
  search validates the remaining input. `REGEX_LIMIT` signals exhausted
  capacity. Syntax errors, disabled features and malformed programs have
  distinct statuses. Only `REGEX_NO_MATCH` means a valid record missed.

## Selecting features and memory

Set [configuration flags](../src/lib/text/regex/regex.conf.h) for every
library and sketch translation unit. Some flags change structure layouts.

| `REGEX_CONF_` suffix | Default with regex enabled | Effect |
|---|---|---|
| `COMPILE` | 0 on AVR, 1 elsewhere | Runtime parser and caller-provided compiler stack |
| `MAX_STATES` | 32 on AVR, 128 elsewhere | Program limit from 1 to 255 and size of the visited bitset |
| `DEPTH` | 8 | Runtime compiler nesting limit |
| `CLASSES`, `ALTERNATION`, `REPEAT` | 1 each | Class and range tests, alternatives, greedy repeats |
| `NAMED` | 0 | Requires classes. `\d` uses ASCII digits, `\w` uses those digits, underscore and `rune32_isalpha`, `\s` uses `rune32_isspace`. Uppercase escapes complement them. |
| `IGNORECASE` | 0 | Allows `REGEX_ICASE` using simple rune case mappings |
| `SEARCH`, `STREAM` | 1 each | Search and incremental feed/finish APIs |
| `CAPTURES` | 0 | Maximum saved groups per path |
| `SPANS` | 1 when captures are enabled, otherwise 0 | Whole-match offsets, required for groups |

`PROTODUINO_UNICODE_LEVEL` controls classification and case tables.
Level 0 supplies ASCII predicates. Level 2 supplies the existing BMP tables.
Literals and explicit ranges support all Unicode scalars at either level.

The version 1 program takes `8 + 5 × states + 6 × range entries` bytes.
The compiler accepts at most 255 range entries. The loader checks lengths,
jumps, scalars, features and configured capacities. The matcher needs
`sizeof(regex_t) + 2 × states × sizeof(regex_thread_t)` bytes per stream.
A boolean thread costs one byte. Spans add two 32-bit offsets per group,
including group zero, plus any alignment padding. The temperature pattern
uses 69 bytes of flash and a 22-byte boolean workspace for 11 states.
The AVR sketch builder skips the library on ATtiny.

## Streaming and IPC

Keep the wire format UTF-8. [utf8_feed_t](../src/lib/text/utf8_feed.h)
holds one `rune32_t` accumulator and continuation bounds. The matcher can
release the first two bytes of a four-byte scalar before the others arrive.
It keeps no input pointers, decoded text array or record buffer.

1. Initialize once. For the next record call `regex_reset`.
2. Give `regex_feed(&m, data, len, &used, &budget)` a `uint16_t` budget
   and a `size_t` for `used`. Release exactly `used` bytes, including on
   `REGEX_YIELD`. A yield can occur with zero bytes consumed while exploring
   branches or ranges. Resume with fresh budget and the unread suffix.
3. `REGEX_NEED_INPUT` means the chunk is exhausted. At an actual record
   boundary call `regex_finish(&m, &budget)` after supplying the last byte.
   Repeat finish on yield. A chunk boundary never implies `$`.
4. Handle a terminal result or error, read any spans, then reset.
   A record can contain at most `UINT32_MAX - 1` bytes.

Each unit pays for a byte, an instruction, a range test or a path-selection
step. The cost of a unit varies with the configuration. The synchronous
`regex_match` convenience call runs to completion.

[Example 34](../examples/4-modules/34-regex/34-regex.ino) connects
`serial:0 | regex | serial:0`. The module needs `PROCESS_CONF_PIPELINES`
and `REGEX_CONF_STREAM`. Assign `filter.matcher` after `process_new` clears
the instance and before dispatch. The matcher and workspace live outside
the scheduler's 255-byte process size limit.

The process borrows a contiguous prefix with [ipc_pipe_peek](ipc.md#borrowing-bytes-in-place)
and releases consumed bytes with `ipc_pipe_discard`. Only one reader may
own that pipe. Matching runs outside the interrupt and the critical section.
The default LF delimiter is excluded from the input. Each record produces
`1` for match, `0` for miss or `!` for invalid input or a limit error.
Malformed records are drained to the next delimiter.

- `REGEX_PIPE_CONF_BUDGET` defaults to 128 units per dispatch. Example 34
  uses 512. The process waits on empty input, keeps pending output when
  blocked and posts at most one continuation on the global queue. Run
  `process_loop()` so ticks retry stalled output, a full queue or private
  inbox configurations. Size buffers and test throughput for your traffic.
- `REGEX_PIPE_CONF_DELIMITER` accepts one ASCII byte. `REGEX_PIPE_CONF_SIZE`
  sets the module's own ring size, default 16. A connected serial source
  supplies its RX ring instead.
- `REGEX_PIPE_CONF_FORWARD=1` allows a caller-supplied `filter.record` and
  `filter.capacity`. Forwarding a match after a decision at EOF requires
  retaining the original bytes. Accepted records replay verbatim with the
  delimiter. Invalid or oversized records increment `filter.dropped`.
  With no buffer, validation continues to emit status bytes.
- `IPC_CONF_FAST_BYTE=1` opts into the single-byte ring fast path and keeps
  AVR serial TX draining in its interrupt. It is off by default.

## Builds and checks

```sh
bash tools/build_sketch.sh atmega328p 16000000 examples/7-text-ui/27-regex/27-regex.ino -DREGEX_CONF_ENABLED=1
bash tools/build_rp2.sh rp2040 examples/4-modules/34-regex/34-regex.ino -DREGEX_CONF_ENABLED=1 -DPROCESS_CONF_CORES=2
tools/test_regex.sh
tools/test_regex.sh avr rp2
```

The host checks need a C compiler and Bash. With the optional Python
`google-re2` package, run `python3 tools/tests/regex_reference.py` for
90,000 generated comparisons of full matches, searches and capture offsets
within the shared dialect. The optional target suites use
`PROTOSIM` (default `../protosim/bin/protosim`), avr-gcc for AVR, and
`PICO_SDK_PATH`, CMake and arm-none-eabi-gcc for RP2. The AVR tests also
place a program at flash address `0x11000` on the ATmega2560.

Whole-sketch measurements with AVR GCC 15.3 and Arm GCC 14.2, Pico SDK 2.2.
The rich configuration enables runtime compilation, four capture slots,
named classes and case mapping. The serial tests enable `IPC_CONF_FAST_BYTE`.
RP2040 serial runs the matcher on core 1. Static RAM excludes stack.

| Sketch | Target | Flash bytes | Static RAM bytes | Observed stack bytes |
|---|---|---:|---:|---:|
| [27](../examples/7-text-ui/27-regex/27-regex.ino) flash only | ATmega328P | 3,516 | 85 | 56 |
| 27 rich | ATmega2560 | 12,170 | 1,206 | 119 |
| 27 rich | RP2040 | 20,972 | 4,560 | 288 |
| 27 rich | RP2350 | 20,056 | 4,172 | Build only |
| 34 serial | ATmega328P | 6,638 | 532 | 112 |
| 34 serial | ATmega2560 | 7,532 | 536 | 130 |
| 34 serial | RP2040 | 20,312 | 4,832 | 300 core 0, 316 core 1 |
| 34 serial | RP2350 | 18,964 | 4,444 | Build only |

The stack figures are samples from an instrumented Protosim run of these
examples. They describe the exercised paths only. A separate 115200 baud
test used a temporary simulator build with UART injection paced for 8N1.
The two AVR examples of the serial filter each returned the expected 3,000
status bytes for 1,000 repetitions of `T=-42°C\nT=bad\nT=0°C\n`.
Physical board timing and worst-case stack use still require measurement.

## Campaign for a generated DFA

**Router.** Keep the NFA for dynamic patterns, captures and search.
Add a host-only generation mode for fixed, whole-record boolean matching.
Use the same UTF-8 decoder, record framing, statuses and budget contract.
This campaign describes future work.

For `^T=-?[0-9]+°C$`, subset construction gives eight reachable states
including the dead state. Seven input classes distinguish `T`, `=`, `-`,
digits, `°`, `C` and everything else. A dense byte table takes 56 bytes
before classification, header and acceptance data. Recognition needs one
state index in place of the 22-byte active lists. A single table transition
per scalar could help sustained throughput. Measure classification and
flash access costs along with the transition.

| Work order | Depends on | Acceptance gate |
|---|---|---|
| 01 · Host generation | Existing validated NFA | Add `tools/regexc --dfa`. Partition scalar ranges, merge equivalent columns, compute reachable subsets and handle start and EOF explicitly. Reject unsupported features. Cap both states and total output bytes with a diagnostic. |
| 02 · Flash executor | 01 | Emit a distinct versioned format and read-only tables. Select the driver at build time. Share the decoder and pipe adapter. A DFA-only link has no parser, NFA interpreter or thread lists. |
| 03 · Equivalence | 02 | Compare both engines on every split, one-unit budgets, empty records, anchors, malformed suffixes and supplementary scalars. Require identical statuses and consumed prefixes at record boundaries. |
| 04 · Target decision | 03 | Compare flash, stack, per-stream RAM and cycles per record on both AVRs and RP. Use a generated DFA only where the measured tradeoff warrants it. Keep the NFA available when generation exceeds a project's cap. |
