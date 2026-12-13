# Shell campaign

## Router

Finish the numbered orders in sequence, then return to the [library campaign](library-campaign.md)
and [TUI roadmap](tui-roadmap.md). Keep the numeric shell, loader and read-only
monitor usable without the optional features. Exercise each change through the
scheduler, host tests and simulated UARTs. Physical devices have a separate gate.

| Order | Depends on | Status | Acceptance gate |
|---|---|---|---|
| SH01 | Scheduler 12 | Verified in simulation | Reject invalid IDs, incomplete pipe writes and overlong commands without executing a prefix. |
| SH02 | SH01 | Verified in simulation | Launch a registered type by name or number with stable arguments through INIT. |
| SH03 | SH02 | Verified in simulation | Bound argument count, storage, quoted strings, decimal conversion and module-specific ranges. |
| SH04 | SH03 | Next | Run separate instances with unique shell names, independent lifetimes and storage. |
| SH05 | SH04 | Pending | Launch a pipeline, wait for initialization and unwind failures without disturbing existing processes. |
| SH06 | SH05 | Pending | Inspect and validate live updates without losing a working configuration. |
| SH07 | SH06 | Pending | Stream per-module usage and limits from flash. |
| SH08 | SH07 | Pending | Persist a configuration, detect corrupt data and survive interrupted saves. |
| SH09 | SH08 | Pending | Run bounded startup and manual scripts, yield between commands and stop on error. |
| SH10 | SH09 | Pending | Opt into history, line editing and completion. Preserve UTF-8 boundaries. |

## SH01–SH03 · Starting processes

Try [40-shell](../examples/5-systems/40-shell/40-shell.ino). The sketch starts
a ticker at boot. Enter one line at a time.

```text
kill ticker
run ticker 100
join ticker serial:0
```

The ticker now emits a digit every 100 ms. Its numeric equivalent is
`run 0 100`. The loader's flash slots and the separate PC port accept only
argument-free starts. A full input pipe returns `?` and accepts zero bytes
when the entire `write` payload cannot fit. Wait for room before retrying.
The shell counts UTF-8 bytes including a final zero in each buffer.

| Define before including `mod/shell.h` | Default | Effect |
|---|---|---|
| `SHELL_CONF_NAMES` | 0 | Match an exact registered name as well as a decimal index. |
| `SHELL_CONF_ARGS` | 0 | Enable `SHELL_MODULE_ARGS(type, instance, slot, configure)`. |
| `SHELL_CONF_ARG_BYTES` | 24 | Text space per `shell_slot_t`, including a zero per word. |
| `PROCESS_CONF_MAX_ARGS` | 4 | Capacity of the scheduler's argument vector. Use the same value throughout the build. |

Allocate a separate static `shell_slot_t` per parameterized instance. A
plain `SHELL_MODULE` rejects extra words. Single and double quotes group
words and a backslash quotes the next byte. Unmatched quotes, a dangling
escape, overflow and out-of-range numbers reject the launch. The module
receives a `process_args_t *` in the data of `PROCESS_EVENT_INIT`.
Keep the slot alive as long as the process can read it. See
[process startup](scheduler.md#64-process_new).

A configuration callback checks all arguments without side effects when
the process pointer is null. For an accepted vector it applies the same
values to the new instance before INIT. Use a null callback to consume the
vector directly. Include `mod/shell/bindings.h` after the shell and selected
modules for `shell_ticker` (1–65535 ms with `TICKER_CONF_RUNTIME`),
`shell_smooth` (shift 1–8) and `shell_curve` (four bytes with increasing
input and nondecreasing output limits).

### Evidence

Before SH01, `run 20` and `run 2xyz` both started module 2. A nine-byte
write reached the reader as seven bytes. A degree sign could lose its
second byte. In `tools/test_shell.sh host avr rp2` all four UARTs reject
these four commands, deliver `OK` on retry and emit four digits by 630 ms.
Host checks include ring wrap, input with an embedded zero, delayed INIT
and the four combinations of names and arguments.

| 40-shell target | v0.0.4 flash / static RAM | SH03 numeric only | SH03 names and arguments |
|---|---:|---:|---:|
| ATmega328P | 7550 / 613 | 7880 / 613 | 8644 / 646 |
| ATmega2560 | — | 8076 / 613 | 8844 / 646 |
| RP2040 | 15768 / 2340 | 16248 / 2340 | 17088 / 2384 |
| RP2350 | 14644 / 1976 | 15068 / 1976 | 15812 / 2020 |
