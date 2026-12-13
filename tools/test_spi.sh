#!/usr/bin/env bash
# Standalone, scheduler and software SPI. Pass host avr rp2 for all checks.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"

host() {
    local flags=(-O2 -Isrc -Wall -Wextra -Werror)
    local test
    for test in spi spi_soft; do
        "${CC:-cc}" -std=c99 -pedantic "${flags[@]}" "tools/tests/$test.c" -o "$tmp/c"
        "$tmp/c"
        echo "PASS $test C99"
        "${CXX:-c++}" -std=c++11 -x c++ -pedantic "${flags[@]}" "tools/tests/$test.c" -o "$tmp/cpp"
        "$tmp/cpp"
        echo "PASS $test C++11"
    done
    local inbox pipes
    for inbox in 0 1; do
        for pipes in 0 1; do
            "${CC:-cc}" -std=gnu11 "${flags[@]}" -Isrc/sys -Wno-comment -Wno-implicit-fallthrough \
                -DPROCESS_CONF_EVENT_INBOX="$inbox" -DPROCESS_CONF_PIPELINES="$pipes" \
                tools/tests/spi_process.c src/sys/{process,ipc}.c -o "$tmp/process"
            "$tmp/process"
            echo "PASS SPI process inbox=$inbox pipelines=$pipes"
        done
    done
}

tiny() {
    local chip=$1 address
    avr-gcc -std=gnu11 -Isrc -mmcu="$chip" -DF_CPU=8000000UL -Os -Wall -Wextra -Werror \
        tools/tests/spi_tiny.c -o "$tmp/tiny.elf"
    bash tools/lib/sketch_size.sh avr "$tmp/tiny.elf"
    address=$(avr-nm "$tmp/tiny.elf" | awk '$3 == "result" {print $1}')
    address=$((0x$address - 0x800000))
    "$sim" "$tmp/tiny.elf" -m "$chip" -f 8000000 --warp -b spi_done \
        -w "$address:1:result" --max-steps 10000 --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
        { tail -12 "$tmp/log"; exit 1; }
    grep 'BREAKPOINT HIT: spi_done' "$tmp/log"
    grep -q 'size=1 = 0x2a ' "$tmp/log"
    echo "PASS standalone $chip"
}

board() {
    local chip=$1 mode
    local build args=()
    if [[ $chip == atmega* ]]; then
        build=(bash tools/build_sketch.sh "$chip" 16000000)
        args=(-m "$chip")
    else
        build=(bash tools/build_rp2.sh "$chip")
    fi
    for mode in 0 1 2; do
        echo "== $chip mode=$mode =="
        "${build[@]}" tools/tests/spi_bench.ino -DSPI_BENCH_MODE="$mode"
        "$sim" "tools/out/spi_bench-$chip.elf" "${args[@]}" --warp --run-ms 250 \
            --exit-on-uart '<DONE>' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
            { tail -12 "$tmp/log"; cat "$tmp/uart"; exit 1; }
        cat "$tmp/uart"
        echo
        grep -q '^PASS' "$tmp/uart"
        grep -q '<DONE>' "$tmp/uart"
    done

    local sketch=examples/4-modules/38-spi/38-spi.ino
    local elf="tools/out/38-spi-$chip.elf"
    local pins=(GP2 GP3 GP4 GP5 GP6)
    if [[ $chip == atmega* ]]; then pins=(B0 B1 B2 B3 B4); fi
    "${build[@]}" "$sketch" -DSPI_EXAMPLE_GPIO=1
    "$sim" "$elf" "${args[@]}" --warp --run-ms 170 --uart0-out "$tmp/uart" \
        --pin-log "${pins[0]}" --pin-log "${pins[1]}" --pin-log "${pins[2]}" \
        --pin-log "${pins[3]}" --pin-set "${pins[4]}:1" > "$tmp/log" 2>&1 ||
        { tail -12 "$tmp/log"; exit 1; }
    printf '\xff%.0s' {1..8} > "$tmp/expected"
    cmp "$tmp/expected" "$tmp/uart"
    awk -v a="${pins[0]}" -v b="${pins[1]}" -v sck="${pins[2]}" -v mosi="${pins[3]}" \
        -f tools/tests/spi_pins.awk "$tmp/log"
    echo "PASS GPIO chip selects, clock and data $chip"

    "${build[@]}" "$sketch"
    "$sim" "$elf" "${args[@]}" --warp --run-ms 170 \
        --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
        { tail -12 "$tmp/log"; exit 1; }
    printf 'SPI \xe2\x9c\x93\n' > "$tmp/expected"
    cmp "$tmp/expected" "$tmp/uart"
    echo "PASS loopback example $chip"
}

if (($# == 0)); then set -- host; fi
for arch in "$@"; do
    case "$arch" in
        host) host ;;
        avr)
            for chip in attiny25 attiny45 attiny85; do tiny "$chip"; done
            board atmega328p
            board atmega2560 ;;
        rp2)
            board rp2040
            board rp2350 ;;
        *) echo "usage: $0 [host] [avr] [rp2]" >&2; exit 2 ;;
    esac
done
