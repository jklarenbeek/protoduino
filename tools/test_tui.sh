#!/usr/bin/env bash
# Host checks always run. Default to the AVR examples, or select host, avr, rp2.
# RP2 needs PICO_SDK_PATH and arm-none-eabi-gcc. Set SANITIZE=1 for host checks.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -Wno-parentheses -Wno-comment
       -Wno-implicit-fallthrough -Isrc -Isrc/sys -DTUI_RENDER_MODE=TUI_RENDER_BUFFERED)
if [[ ${SANITIZE:-0} == 1 ]]; then
    flags+=(-fsanitize=address,undefined -fno-omit-frame-pointer)
fi
for reuse in 0 1; do
    for bytes in 4 8; do
        echo "== host, reuse=$reuse, glyph bytes=$bytes =="
        "${CC:-cc}" "${flags[@]}" -DTUI_SCREEN_REUSE="$reuse" -DTUI_SCREEN_GLYPH_BYTES="$bytes" \
            tools/tests/tui_screen.c src/lib/tui/{tui_layout,tui_scroll,tui_screen}.c \
            src/lib/text/{utf8,rune16,rune32,mcurses,ansi}.c src/sys/ipc.c -o "$tmp/screen"
        "$tmp/screen"
    done
done

for mode in 0 1 2; do
    for glyph in 4 28; do
        "${CC:-cc}" "${flags[@]}" -DTUI_CONF_CANVAS=1 -DTUI_CONF_MOUSE=1 \
            -DTUI_SCREEN_WIDTH_PROFILE="$mode" -DTUI_SCREEN_GLYPH_BYTES="$glyph" \
            tools/tests/tui_extra.c src/lib/tui/{tui_layout,tui_scroll,tui_screen}.c \
            src/lib/text/{utf8,rune16,rune32,mcurses,ansi}.c src/sys/ipc.c -o "$tmp/extra"
        "$tmp/extra"
        echo "PASS width profile=$mode glyph=$glyph canvas and mouse"
    done
done

sim="${PROTOSIM:-../protosim/bin/protosim}"
out=tools/out
demo=examples/7-text-ui/22-tui-render/22-tui-render.ino

# Compile and run before comparing anything. A failed build must never
# fall through to a stale ELF or a previous UART capture.
capture() {
    local sketch=$1 path=$2 name
    shift 2
    name=${sketch##*/}
    bash "${builder[@]}" "$sketch" "$@" > "$tmp/build.log" 2>&1 ||
        { tail -20 "$tmp/build.log"; exit 1; }
    tail -1 "$tmp/build.log"
    "$sim" "$out/${name%.ino}-$chip.elf" "${target[@]}" --warp --exit-on-uart '<DONE>' \
        --run-ms 30000 --uart0-out "$path" > "$tmp/sim.log" 2>&1 ||
        { tail -12 "$tmp/sim.log"; exit 1; }
    grep -q '<DONE>' "$path"
    if grep -q 'FAIL' "$path"; then echo "FAIL in $path"; exit 1; fi
}

test_target() {
    local chip=$1 mode
    local -a target=() baud=() budget=() builder
    if [[ $chip == rp2040 || $chip == rp2350 ]]; then
        builder=(tools/build_rp2.sh "$chip")
        baud=(-DTUI22_BAUD=UART_BAUD_115200)
    else
        builder=(tools/build_sketch.sh "$chip" 16000000)
        target=(-m "$chip" -f 16000000)
    fi
    echo "== $chip, full and damage-tracked =="
    capture "$demo" "$out/tui-full-$chip.txt" "${baud[@]}" -DTUI22_FULL_REDRAW
    mv "$out/22-tui-render-$chip.elf" "$out/22-tui-render-full-$chip.elf"
    if [[ $chip != atmega328p ]]; then
        capture "$demo" "$out/tui-screen-$chip.txt" "${baud[@]}" -DTUI_RENDER_MODE=TUI_RENDER_BUFFERED
        mv "$out/22-tui-render-$chip.elf" "$out/22-tui-render-screen-$chip.elf"
    else
        budget=(--budget F=0)
    fi
    capture "$demo" "$out/tui-$chip.txt" "${baud[@]}"
    node tools/vt-compare.mjs 12 40 "$out/tui-$chip.txt" "$out/tui-full-$chip.txt" \
        --frames ABCDEFGHIJK --budget B=0 --budget D=24 --budget H=80 "${budget[@]}"
    if [[ $chip == atmega328p ]]; then
        capture examples/7-text-ui/25-tui-robust/25-tui-robust.ino "$out/tui-robust.txt"
        local checks
        checks=$(grep -c '^PASS' "$out/tui-robust.txt" || true)
        (( checks >= 19 )) || { echo "Only $checks of 19 robustness checks passed"; exit 1; }
        echo "PASS $checks robustness checks"
        return
    fi

    echo "== $chip, buffered against full redraw =="
    node tools/vt-compare.mjs 12 40 "$out/tui-screen-$chip.txt" "$out/tui-full-$chip.txt" \
        --frames ABCDEFGHIJK --budget A=800 --budget B=0 --budget C=15 --budget D=19 \
        --budget E=138 --budget F=182 --budget G=127 --budget H=20 \
        --budget I=107 --budget J=109 --budget K=115
    local normal="$out/tui-bench-$chip-BUFFERED.txt" compact="$out/tui-bench-$chip-compact.txt"
    echo "== $chip, buffered without row reuse =="
    capture tools/tests/tui_bench.ino "$compact" -DTUI_RENDER_MODE=TUI_RENDER_BUFFERED -DTUI_SCREEN_REUSE=0
    grep -q '^PASS' "$compact"
    mv "$out/tui_bench-$chip.elf" "$out/tui_bench-compact-$chip.elf"
    for mode in DAMAGE BUFFERED; do
        echo "== $chip, $mode renderer =="
        capture tools/tests/tui_bench.ino "$out/tui-bench-$chip-$mode.txt" "-DTUI_RENDER_MODE=TUI_RENDER_$mode"
        grep -q '^PASS' "$out/tui-bench-$chip-$mode.txt"
        cat "$out/tui-bench-$chip-$mode.txt"
        echo
    done
    # Compare bytes and idle latency with the same compiler and simulator.
    awk '
        !/^(first|same|digit) / { next }
        NR == FNR {
            bytes[$1] = $4
            if ($1 == "same") { elapsed = $2; longest = $3 }
            next
        }
        !($1 in bytes) || $4 != bytes[$1] { exit 1 }
        { delete bytes[$1]; ++frames }
        $1 == "same" {
            if ($4 != 0 || elapsed >= $2 || longest >= $3) exit 1
            printf "Idle frame %d -> %d us, longest call %d -> %d us\n", $2, elapsed, $3, longest
        }
        END { if (frames != 3) exit 1 }
    ' "$normal" "$compact" || { echo "FAIL $chip buffered timing or output size"; exit 1; }
}

for arch in "${@:-avr}"; do
    case "$arch" in
        host) ;;
        avr) test_target atmega328p; test_target atmega2560 ;;
        rp2)
            test_target rp2040
            test_target rp2350
            # A terminal can look right even when a short line leaks
            # extra NULs. Compare the complete streams on both chips.
            for prefix in tui-full tui tui-screen; do
                cmp "$out/$prefix-rp2040.txt" "$out/$prefix-rp2350.txt"
            done
            echo "PASS identical RP2040 and RP2350 terminal output" ;;
        *) echo "usage: $0 [host] [avr] [rp2]" >&2; exit 2 ;;
    esac
done
echo "all passed"
