# Archived ncurses prototype

These are the original window and terminal experiments, including the
sketch that used them. They are outside `src/` and `examples/` so Arduino
and the Pico SDK can build the library without compiling this prototype.

The prototype expects the former `vterm.h` escape matcher and `ipc_pool_t`.
It does not build with the current API. For a working terminal, start with
the [mcurses dashboard](../../examples/7-text-ui/21-process-mcurses/21-process-mcurses.ino).
The [ANSI parser](../../docs/ansi.md) and [TUI roadmap](../../docs/tui-roadmap.md)
describe the current input and rendering interfaces.
