"""Compare actual cursor advances on a terminal or an embedded VTE widget."""
import json
import os
import re
import select
import sys
import termios
import time
import tty

CASES = ["a", "e\u0301", "界", "👩", "👩‍💻", "👍🏽", "🇳🇱", "❤️", "1️⃣", "👨‍👩‍👧‍👦"]


def measure(get_column):
    widths = {text: get_column(text) for text in CASES}
    with open(sys.argv[3], encoding="utf-8") as clips:
        for line in clips:
            expected, text = line.rstrip("\n").split(" ", 1)
            actual = get_column(text)
            assert actual == int(expected), (text, expected, actual)
    return widths


def probe():
    # A fresh terminal on a private display runs only this child.
    saved = termios.tcgetattr(0)
    try:
        tty.setraw(0)

        def column(text):
            os.write(1, ("\x1b[2J\x1b[H" + text + "\x1b[6n").encode())
            reply = b""
            deadline = time.monotonic() + 2
            while not reply.endswith(b"R"):
                if not select.select([0], [], [], max(0, deadline - time.monotonic()))[0]:
                    raise RuntimeError("no cursor report")
                reply += os.read(0, 64)
            return int(re.fullmatch(rb"\x1b\[1;([0-9]+)R", reply)[1]) - 1

        return measure(column)
    finally:
        termios.tcsetattr(0, termios.TCSANOW, saved)


def vte():
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("Vte", "2.91")
    from gi.repository import GLib, Gtk, Vte
    window = Gtk.Window()
    terminal = Vte.Terminal()
    window.add(terminal)
    window.show_all()

    def column(text):
        terminal.feed(("\x1b[2J\x1b[H" + text).encode())
        loop = GLib.MainLoop()
        GLib.timeout_add(60, loop.quit)
        loop.run()
        return terminal.get_cursor_position()[0]

    return measure(column)


if __name__ == "__main__":
    result = vte() if sys.argv[1] == "vte" else probe()
    assert result["a"] == 1 and result["界"] == 2, result
    with open(sys.argv[2], "w", encoding="utf-8") as output:
        print(json.dumps(result, ensure_ascii=False), file=output)
