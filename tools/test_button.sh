#!/usr/bin/env bash
# Host checks by default. Pass host avr rp2 for all builds and pin replays.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"

host() {
    local flags=(-O2 -Isrc -Wall -Wextra -Werror)
    "${CC:-cc}" -std=c99 -pedantic "${flags[@]}" tools/tests/button.c -o "$tmp/c"
    "$tmp/c"
    "${CXX:-c++}" -std=c++11 -x c++ -pedantic "${flags[@]}" tools/tests/button.c -o "$tmp/cpp"
    "$tmp/cpp"
    echo "PASS button, timing and quadrature in C and C++"
    local inbox timing
    for inbox in 0 1; do
        for timing in 0 1; do
            "${CC:-cc}" -std=gnu11 "${flags[@]}" -Isrc/sys -Wno-comment -Wno-implicit-fallthrough \
                -DPROCESS_CONF_EVENT_INBOX="$inbox" -DBUTTON_CONF_TIMING="$timing" \
                tools/tests/button_process.c src/sys/{process,ipc}.c -o "$tmp/process"
            "$tmp/process"
            echo "PASS button process inbox=$inbox timing=$timing"
        done
    done
}

tiny() {
    local chip=$1 raw=$2 address expected=02
    if ((raw)); then expected=06; fi
    avr-gcc -std=gnu11 -Isrc -mmcu="$chip" -DF_CPU=8000000UL -Os -Wall -Wextra -Werror \
        -DBUTTON_TEST_RAW="$raw" tools/tests/button_tiny.c -o "$tmp/tiny.elf"
    bash tools/lib/sketch_size.sh avr "$tmp/tiny.elf"
    address=$(avr-nm "$tmp/tiny.elf" | awk '$3 == "result" {print $1}')
    address=$((0x$address - 0x800000))
    "$sim" "$tmp/tiny.elf" -m "$chip" -f 8000000 --warp -b button_done \
        -w "$address:1:result" --max-steps 5000 --uart0-out "$tmp/uart" > "$tmp/log" 2>&1
    grep 'BREAKPOINT HIT: button_done' "$tmp/log"
    grep -q "size=1 = 0x$expected " "$tmp/log"
    echo "PASS standalone $chip raw=$raw"
}

board() {
    local chip=$1 pin=$2 led=$3 mode delay edge times levels
    local build args=()
    if [[ $chip == atmega* ]]; then
        build=(bash tools/build_sketch.sh "$chip" 16000000)
        args=(-m "$chip")
    else
        build=(bash tools/build_rp2.sh "$chip")
    fi
    for mode in 0 1 2; do
        echo "== $chip mode=$mode =="
        "${build[@]}" tools/tests/button_bench.ino -DBUTTON_BENCH_MODE="$mode"
        "$sim" "tools/out/button_bench-$chip.elf" "${args[@]}" --warp --run-ms 250 \
            --exit-on-uart '<DONE>' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
            { tail -12 "$tmp/log"; cat "$tmp/uart"; exit 1; }
        cat "$tmp/uart"
        echo
        grep -q '^PASS' "$tmp/uart"
        grep -q '<DONE>' "$tmp/uart"
    done

    for edge in 1 0@10 1@12 0@14 1@40 0@42 1@44; do
        args+=(--pin-set "$pin:$edge")
    done
    for delay in 0 10; do
        if ((delay)); then
            times="24 54"
            levels=10
        else
            times="10 12 14 40 42 44"
            levels=101010
        fi
        "${build[@]}" examples/4-modules/36-button/36-button.ino -DBUTTON_DEMO_DEBOUNCE_MS="$delay"
        "$sim" "tools/out/36-button-$chip.elf" "${args[@]}" --pin-log "$led" --warp \
            --run-ms 64 --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
            { tail -12 "$tmp/log"; exit 1; }
        awk -v pin="$led" -v times="$times" -v levels="$levels" '
          BEGIN { n = split(times, t, " ") }
          $1 == "[PIN]" && index($2, pin "=") == 1 {
            print
            ++i
            if ($2 != pin "=" substr(levels, i, 1) || $4 < t[i] || $4 >= t[i] + 2) bad = 1
          }
          END { exit (bad || i != n) }
        ' "$tmp/log" || { tail -16 "$tmp/log"; exit 1; }
        echo "PASS pin replay $chip debounce=$delay"
    done
}

if (($# == 0)); then set -- host; fi
for arch in "$@"; do
    case "$arch" in
        host) host ;;
        avr)
            for chip in attiny25 attiny45 attiny85; do
                tiny "$chip" 1
                tiny "$chip" 0
            done
            board atmega328p D2 B5
            board atmega2560 E4 B7 ;;
        rp2)
            board rp2040 GP2 GP25
            board rp2350 GP2 GP25 ;;
        *) echo "usage: $0 [host] [avr] [rp2]" >&2; exit 2 ;;
    esac
done
