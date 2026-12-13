# UTF-8 regular expressions

Enable `-DREGEX_CONF_ENABLED=1` across the build. Include
[regex.h](../src/lib/text/regex/regex.h) for matching, and
[mod/regex.h](../src/mod/regex.h) only when a process will read a pipe.
The matcher works without a scheduler. There is no heap allocation,
recursive descent or recursive backtracking.

Choose one executor across all C and C++ files. All three use the same
UTF-8 input, matching calls and pipe adapter. Only the selected executor
is compiled.

| What the sketch needs | Executor | Additional build flag |
|---|---|---|
| Stream a pattern, search or return byte offsets | [Thompson NFA](../src/lib/text/regex/execute.c) | Default |
| Validate a fixed record with very little state | [Generated DFA](#fixed-records-with-a-generated-dfa) | `-DREGEX_CONF_DFA=1` |
| Require an earlier field to repeat in a bounded record | [Backtracking](#backreferences-and-bounded-records) | `-DREGEX_CONF_BACKTRACK=1` |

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

For runtime patterns with Thompson or backtracking, enable
`REGEX_CONF_COMPILE`. Replace the open call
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

Both paths use the same [parser](../src/lib/text/regex/compile.c).
Thompson and backtracking read version 1 programs. A program containing a
backreference requires backtracking with that feature enabled. The DFA
reads version 2 tables. The [loader](../src/lib/text/regex/program.c)
checks the version, lengths and references before publishing a program.

## Fixed records with a generated DFA

For a fixed yes/no question such as “is this a temperature reading?”,
generate the table once on the host. The following commands reproduce
the [header](../examples/4-modules/34-regex/temperature_dfa.h) used by
[example 34](../examples/4-modules/34-regex/34-regex.ino) and build the
serial filter for an ATmega328P.

```sh
dir=examples/4-modules/34-regex
tools/regexc --dfa --max-states 32 temperature '^T=-?[0-9]+°C$' > "$dir/temperature_dfa.h"
bash tools/build_sketch.sh atmega328p 16000000 "$dir/34-regex.ino" \
  -DREGEX_CONF_ENABLED=1 -DREGEX_CONF_DFA=1 -DREGEX_CONF_DFA_SPARSE=0 \
  -DIPC_CONF_FAST_BYTE=1 -DREGEX_PIPE_CONF_BUDGET=16
```

Use `regex_open_P` as above and pass `regex_init(&m, &program, NULL, 0, 0)`.
All per-stream state fits in `sizeof(regex_t)`. The compatibility macro
`REGEX_WORKSPACE` declares a null pointer in this configuration and the
initializer ignores its size. One flash table can serve many streams.

For a synchronous sketch, copy
[example 27](../examples/7-text-ui/27-regex/27-regex.ino) and generate
its `temperature.h` with `tools/regexc --dfa`. Build with
`REGEX_CONF_ENABLED=1`, `REGEX_CONF_DFA=1`, `REGEX_CONF_STREAM=0` and
`PROCESS_CONF_PIPELINES=0`. This keeps `regex_match` and the hardware
UART available while omitting the feed/finish API and serial pipe
adapter. For this header you can also set `REGEX_CONF_DFA_SPARSE=0`.

The [generator](../tools/regex_dfa.c) supports literals, dot, explicit
and negated scalar ranges, grouping, alternation, `?`, `*`, `+`, `^` and
`$`. It always matches an entire record, case sensitively. Use explicit
`[0-9]` for digits. Named classes such as `\d`, captures, backreferences,
spans, case folding, search and on-device compilation are unavailable.
An impossible match still consumes and checks the remaining UTF-8.

Choose the limits for the device before generating a header.

- `--max-states N` limits reachable DFA states, including the dead state
  if reachable. The tool defaults to 255. Use the target's
  `REGEX_CONF_MAX_STATES` to catch oversized tables before deployment.
  Some short expressions expand exponentially. The device returns
  `REGEX_LIMIT` for a table above its state limit.
- `--max-bytes N` limits the entire table to 1–65,535 bytes, default
  65,535. The tool chooses the longest direct lookup prefix ending at
  a class boundary that fits. Other scalars use sorted boundaries.
  For this pattern the default table takes 242 bytes and
  `--max-bytes 113` gives a 113-byte table with 12 sparse boundaries.
  Exceeding either cap gives a diagnostic and no header. Keep the
  Thompson build available when a pattern outgrows the target.
- Leave `REGEX_CONF_DFA_SPARSE=1` unless **every** header reports
  `0 sparse boundaries`. Setting it to 0 removes the binary search and
  its cursor. Opening a table with sparse boundaries then returns
  `REGEX_UNSUPPORTED`. Direct lookup still accepts the full Unicode
  scalar range through an implicit default column.

On the simulated ATmega328P the direct-only build took 22 bytes per
stream and ran this match 3.68 times as fast as Thompson at 65 bytes
per stream. The table costs 173 more bytes per pattern for this example.
Compare [all four configurations](optimization-campaign.md#generated-dfa-and-interrupt-polls)
with your own patterns and input before choosing a build.

## Backreferences and bounded records

[Example 28](../examples/7-text-ui/28-regex-backtrack/28-regex-backtrack.ino)
accepts `温度:温度` and rejects `温度:湿度`. Group 1 captures the first
field. The instruction `\1` compares it with the bytes after the colon.
Generate the flash program with the same host tool.

```sh
tools/regexc --capture repeated '^([^:]+):\1$' > repeated.h
```

For runtime compilation, pass `REGEX_CAPTURE` to `regex_compile` and escape
the backslash in a C string, as in `"^([^:]+):\\1$"`. Numbered references
use the entire decimal number from 1 to 127. The group must already be
closed. Missing, forward and self references give `REGEX_SYNTAX`.
Disabling captures or backreferences gives `REGEX_UNSUPPORTED`.

A group skipped on the chosen path fails its reference. A participating
empty capture matches zero bytes. When a repeated group finishes with an
empty iteration in a pattern with references, the engine can compare that
updated capture and exits the loop to prevent a zero-width cycle. Matching
is byte-exact by default. `REGEX_ICASE` compares pairs of Unicode scalars
using the same simple case mapping as literals.

The backtracker tries the preferred path first. A pending alternative
saves its instruction, byte position, capture offsets and loop history.
On failure the engine restores that snapshot. Ambiguous repeats can
require exponentially many attempts. Three independent limits apply to
one record, including all candidate start positions in search mode.

| Build flag | AVR default | Other default | What it bounds |
|---|---:|---:|---|
| `REGEX_CONF_BACKTRACK_BYTES` | 64 | 512 | Record length in UTF-8 bytes, 1–65,534 |
| `REGEX_CONF_BACKTRACK_FRAMES` | 24 | 64 | Pending alternatives, including their capture history |
| `REGEX_CONF_BACKTRACK_STEPS` | 4,096 | 65,536 | Total validation and matching work across all calls |

Any exhausted limit ends the record with `REGEX_LIMIT`. A scheduler
slice ending returns `REGEX_YIELD` and preserves the remaining total.
Steps include validation bytes, instructions, start attempts, retries,
range tests and each byte compared by a reference, or each scalar pair
under `REGEX_ICASE`. Call `regex_reset` to start a fresh record.

`REGEX_WORKSPACE(work, states)` reserves the configured frame count for
backtracking. Input length and ambiguity determine the required depth.
For a smaller instance, pass an array such as `regex_thread_t work[8]`
and its actual `sizeof(work)` to `regex_init`. If both alternatives and
repeats are disabled the default is one frame. Per-stream RAM is
`sizeof(regex_t) + sizeof(work)`. Each frame has a 16-bit byte offset,
an instruction byte, four bytes per capture, a visited bitset when repeats
are enabled and any alignment padding. The matcher holds the active path.
With `REGEX_CONF_STREAM=1` it also owns the UTF-8 record buffer.

## Matching rules

- Supply UTF-8 bytes and explicit byte lengths. The C API accepts embedded
  U+0000. A dot consumes one Unicode scalar, including LF. `😀` takes one dot,
  `e` followed by U+0301 takes two. There is no normalization.
- By default the entire record must match. With Thompson or backtracking
  pass `REGEX_SEARCH` to
  `regex_init` for a leftmost search. Earlier alternatives take precedence,
  and `?`, `*` and `+` are greedy. `^` and `$` refer to the record boundaries.
- Use literals, escaped punctuation, `\n`, `\r`, `\t`, grouping, `|`,
  `[a-z]`, `[^0-9]` and explicit scalar ranges such as `[😀-🙏]`.
  Counted or lazy repeats and lookaround are outside this dialect.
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
| `DFA` | 0 | Select generated version 2 tables and boolean whole-record matching |
| `DFA_SPARSE` | 1 | Allow sorted scalar boundaries in DFA programs |
| `BACKTRACK` | 0 | Select the bounded backtracking executor |
| `BACKREF` | 1 for backtracking with capture slots, otherwise 0 | Compile and execute numbered references |
| `COMPILE` | 0 on AVR and for DFA, 1 elsewhere | Runtime parser and caller-provided compiler stack |
| `MAX_STATES` | 32 on AVR, 128 elsewhere | Program limit from 1 to 255. Also sizes the visited bitset for version 1. |
| `DEPTH` | 8 | Runtime compiler nesting limit |
| `CLASSES`, `ALTERNATION`, `REPEAT` | 1 each | Class and range tests, alternatives, greedy repeats |
| `NAMED` | 0 | Requires classes. `\d` uses ASCII digits, `\w` uses those digits, underscore and `rune32_isalpha`, `\s` uses `rune32_isspace`. Uppercase escapes complement them. |
| `IGNORECASE` | 0 | Allows `REGEX_ICASE` using simple rune case mappings |
| `SEARCH`, `STREAM` | 1 each, `SEARCH` off for DFA | Search and incremental feed/finish APIs |
| `CAPTURES` | 1 for backtracking, otherwise 0 | Maximum saved groups per path, up to 127 |
| `SPANS` | 1 when captures are enabled, otherwise 0 | Whole-match offsets, required for groups |

Class, alternation and repeat switches control version 1 instructions.
In version 2 the host has already converted those operations to transitions.
`PROTODUINO_UNICODE_LEVEL` controls classification and case tables.
Level 0 supplies ASCII predicates. Level 2 supplies the existing BMP tables.
Literals and explicit ranges support all Unicode scalars at either level.

The version 1 program takes `8 + 5 × states + 6 × range entries` bytes.
The compiler accepts at most 255 range entries. The loader checks lengths,
jumps, scalars, features and configured capacities. The Thompson matcher needs
`sizeof(regex_t) + 2 × states × sizeof(regex_thread_t)` bytes per stream.
A boolean thread costs one byte. Spans add two 32-bit offsets per group,
including group zero, plus any alignment padding. The temperature pattern
uses 69 bytes of flash and a 22-byte boolean workspace for 11 states.
The AVR sketch builder skips the library on ATtiny.

## Streaming and IPC

Keep the wire format UTF-8. [utf8_feed_t](../src/lib/text/utf8_feed.h)
holds one `rune32_t` accumulator and continuation bounds. The matcher can
release the first two bytes of a four-byte scalar before the others arrive.
No executor keeps a pointer into the pipe or builds a decoded text
array. Thompson and DFA matching consume the borrowed bytes directly.
Backtracking validates and retains a single UTF-8 record during `regex_feed`
and runs the search during `regex_finish`. Synchronous `regex_match`
borrows the original buffer directly on all three engines. For synchronous
backtracking only, use `REGEX_CONF_STREAM=0` to omit the record storage.

1. Initialize once. For the next record call `regex_reset`.
2. Give `regex_feed(&m, data, len, &used, &budget)` a `uint16_t` budget
   and a `size_t` for `used`. Release exactly `used` bytes, including on
   `REGEX_YIELD`. A yield can occur with zero bytes consumed while exploring
   branches or ranges. Resume with fresh budget and the unread suffix.
3. `REGEX_NEED_INPUT` means the chunk is exhausted. At an actual record
   boundary call `regex_finish(&m, &budget)` after supplying the last byte.
   Repeat finish on yield. A chunk boundary never implies `$`.
4. Handle a terminal result or error, read any spans, then reset.
   Thompson and DFA accept up to `UINT32_MAX - 1` bytes. The backtracker uses
   `REGEX_CONF_BACKTRACK_BYTES`.

Each unit pays for a byte, an instruction, a range test or a path-selection
step. The [DFA](../src/lib/text/regex/dfa.h) charges one unit per byte,
per sparse boundary comparison, per transition and for the final EOF
test. A yield after the final byte may still leave a transition pending.
`regex_finish` resumes that work. The cost of a unit varies with the
configuration. The synchronous `regex_match` call runs to completion.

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
- `REGEX_PIPE_CONF_CRLF=1` accepts both LF and CRLF with the LF delimiter.
  A lone CR counts as payload. Forwarding preserves the original line ending.
  The default is off, so CR remains an ordinary byte.
- `REGEX_PIPE_CONF_MAX_BYTES` limits the UTF-8 payload to 1–65,535 bytes,
  excluding the delimiter. Zero, the default, adds no pipe limit. Engine
  and forwarding limits still apply. For validation without matching, use
  the [standalone reader](records.md).
- `REGEX_PIPE_CONF_FORWARD=1` allows a caller-supplied `filter.record` and
  `filter.capacity`. Forwarding a match after a decision at EOF requires
  retaining the original bytes. Accepted records replay verbatim with the
  delimiter. Invalid or oversized records increment `filter.dropped`.
  For backtracking, assign `filter.record = regex_record_buffer(&m)` and
  `filter.capacity = REGEX_CONF_BACKTRACK_BYTES`. The module reuses that
  single buffer and waits for output to drain before reading another record.
  With no buffer, validation continues to emit status bytes.
- `IPC_CONF_FAST_BYTE=1` opts into the single-byte ring fast path and keeps
  AVR serial TX draining in its interrupt. It is off by default.

## Builds and checks

```sh
bash tools/build_sketch.sh atmega328p 16000000 examples/7-text-ui/27-regex/27-regex.ino -DREGEX_CONF_ENABLED=1
bash tools/build_sketch.sh atmega328p 16000000 examples/7-text-ui/28-regex-backtrack/28-regex-backtrack.ino -DREGEX_CONF_ENABLED=1 -DREGEX_CONF_BACKTRACK=1
bash tools/build_rp2.sh rp2040 examples/4-modules/34-regex/34-regex.ino -DREGEX_CONF_ENABLED=1 -DPROCESS_CONF_CORES=2
tools/test_regex.sh
tools/test_regex.sh avr rp2
tools/test_regex_bench.sh avr rp2
```

The host checks need a C compiler and Bash. Two independent checks
use Python's standard `re` module.

```sh
python3 tools/tests/regex_reference.py --dfa
python3 tools/tests/regex_reference.py --backrefs
```

The first compares whole-record results for 100,123 inputs, including
NUL and Unicode scalars where the direct and sparse maps meet. The
second checks 9,600 backreference cases including capture offsets.
With `google-re2` installed, omit the option to run both checks and
compare Thompson and backtracking with RE2 on 90,000 cases each.
That comparison raises the backtracker's limits to 256 frames and
4,000,000 steps. The C suite checks exhaustion separately with small
budgets and one-unit turns. The optional target suites use
`PROTOSIM` (default `../protosim/bin/protosim`), avr-gcc for AVR, and
`PICO_SDK_PATH`, CMake and arm-none-eabi-gcc for RP2. The AVR tests also
place a program at flash address `0x11000` on the ATmega2560.

The following whole-sketch measurements predate optimization order 08.
They used AVR GCC 15.3 and Arm GCC 14.2, Pico SDK 2.2.
The rich configuration enables runtime compilation, four capture slots,
named classes and case mapping. The serial tests enable `IPC_CONF_FAST_BYTE`.
Example 28 uses one capture and the default backtracking limits except
for the four-frame build. That build adds `-DREGEX_CONF_STREAM=0` and
`-DREGEX_CONF_BACKTRACK_FRAMES=4`. Its sample fields fit within four saved
alternatives. Longer fields can hit the frame limit even if the record fits.
The forwarding builds of example 34 use a 16-unit dispatch budget.
RP2040 serial runs the matcher on core 1. Static RAM excludes stack.

| Sketch | Target | Flash bytes | Static RAM bytes | Observed stack bytes |
|---|---|---:|---:|---:|
| [27](../examples/7-text-ui/27-regex/27-regex.ino) flash only | ATmega328P | 3,522 | 85 | 56 |
| 27 rich | ATmega2560 | 12,102 | 1,206 | 119 |
| 27 rich | RP2040 | 21,004 | 4,560 | 296 |
| 27 rich | RP2350 | 20,072 | 4,172 | Build only |
| [28](../examples/7-text-ui/28-regex-backtrack/28-regex-backtrack.ino) flash only | ATmega328P | 3,854 | 388 | 87 |
| 28 synchronous, four frames | ATmega328P | 3,536 | 104 | 77 |
| 28 runtime compiler | ATmega2560 | 8,526 | 534 | 154 |
| 28 runtime compiler | RP2040 | 18,052 | 5,532 | 280 |
| 28 runtime compiler | RP2350 | 17,080 | 5,144 | Build only |
| 34 serial | ATmega328P | 6,644 | 532 | 72 |
| 34 serial | ATmega2560 | 7,510 | 536 | 82 |
| 34 serial | RP2040 | 20,320 | 4,832 | 300 core 0, 316 core 1 |
| 34 serial | RP2350 | 18,980 | 4,444 | Build only |
| 34 backtracking and forwarding | ATmega328P | 7,192 | 853 | 62 |
| 34 backtracking and forwarding | RP2040 | 20,880 | 6,876 | 300 core 0, 316 core 1 |

The stack figures are samples from an instrumented Protosim run of these
examples. They describe the exercised paths only. An earlier 115200 baud
test of the Thompson engine used a simulator build with UART injection paced for 8N1.
The two AVR examples of the serial filter each returned the expected 3,000
status bytes for 1,000 repetitions of `T=-42°C\nT=bad\nT=0°C\n`.
Physical board timing and worst-case stack use still require measurement.

## Campaign for a generated DFA

**Router.** All four gates passed in simulation under
[optimization order 08](optimization-campaign.md#generated-dfa-and-interrupt-polls).
Keep Thompson as the default. Choose the DFA for fixed boolean patterns
that fit the project's limits.

For `^T=-?[0-9]+°C$`, subset construction gives eight reachable states
including the dead state. Seven input classes distinguish `T`, `=`, `-`,
digits, `°`, `C` and everything else. The [version 2 layout](../src/lib/text/regex/internal.h)
takes eight header bytes, one byte per direct map entry, 56 transition
bytes, four bytes per sparse boundary and one byte for the EOF bitmap.
Each stream tracks one state index in place of two active lists.

| Work order | Depends on | Verified gate |
|---|---|---|
| 01 · Host generation | Existing validated NFA | `tools/regexc --dfa` merges equivalent columns across reachable states, treats start and EOF separately, and rejects unsupported features and excess states or bytes. |
| 02 · Flash executor | 01 | The version 2 reader shares the decoder and pipe adapter. The DFA build omits the parser, NFA interpreter and thread lists. AVR tests include a table at `0x11000`. |
| 03 · Equivalence | 02 | [Differential tests](../tools/tests/regex_dfa.c) agree on statuses and consumed prefixes across 48,682 splits with one-unit budgets, including empty records, malformed suffixes and supplementary scalars. |
| 04 · Target decision | 03 | [Measurements](optimization-campaign.md#generated-dfa-and-interrupt-polls) cover both AVRs and RP chips. Direct lookup saved time and per-stream RAM on all four. Keeping sparse lookup available increased total flash on RP for this pattern. |
