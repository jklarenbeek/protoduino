#!/usr/bin/env bash
# Runs Konsole and VTE on a temporary X server, without a user session.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
export HOME="$tmp" XDG_CONFIG_HOME="$tmp/config" XDG_DATA_HOME="$tmp/data"
export XDG_RUNTIME_DIR="$tmp/run" XDG_CACHE_HOME="$tmp/cache" QT_QPA_PLATFORM=xcb
export LANG=C.UTF-8 LC_ALL=C.UTF-8 GDK_BACKEND=x11
unset WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS
mkdir -m 700 "$XDG_RUNTIME_DIR"
script="$PWD/tools/tests/terminal_width.py"
for profile in 1 2; do
    cc -std=gnu11 -O2 -Isrc -Isrc/sys -DTUI_CONF_CANVAS=1 -DTUI_CONF_MOUSE=1 \
        -DTUI_RENDER_MODE=TUI_RENDER_BUFFERED -DTUI_SCREEN_WIDTH_PROFILE=$profile \
        -DTUI_SCREEN_GLYPH_BYTES=28 -DTUI_TERMINAL_PROBE tools/tests/tui_extra.c \
        src/lib/tui/{tui_layout,tui_scroll,tui_screen}.c src/lib/text/{utf8,rune16,rune32,mcurses,ansi}.c \
        src/sys/ipc.c -o "$tmp/probe"
    "$tmp/probe" > "$tmp/clips-$profile"
done
xvfb-run -a dbus-run-session -- timeout 18s konsole --separate --nofork \
    -e python3 "$script" probe "$tmp/konsole.json" "$tmp/clips-1"
echo Konsole
cat "$tmp/konsole.json"
xvfb-run -a dbus-run-session -- python3 "$script" vte "$tmp/vte.json" "$tmp/clips-2"
echo VTE
cat "$tmp/vte.json"
