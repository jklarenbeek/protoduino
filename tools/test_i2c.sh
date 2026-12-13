#!/usr/bin/env bash
# Simulated controller only. Pass host avr rp2 to include all firmware.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"

host() {
    local flags=(-O2 -Isrc -Wall -Wextra -Werror)
    "${CC:-cc}" -std=c99 -pedantic "${flags[@]}" tools/tests/i2c.c -o "$tmp/c"
    "$tmp/c"
    echo "PASS I2C controller C99"
    "${CXX:-c++}" -std=c++11 -x c++ -pedantic "${flags[@]}" tools/tests/i2c.c -o "$tmp/cpp"
    "$tmp/cpp"
    echo "PASS I2C controller C++11"
    local inbox pipes
    for inbox in 0 1; do
        for pipes in 0 1; do
            "${CC:-cc}" -std=gnu11 "${flags[@]}" -Isrc/sys -Wno-comment -Wno-implicit-fallthrough \
                -DPROCESS_CONF_EVENT_INBOX="$inbox" -DPROCESS_CONF_PIPELINES="$pipes" \
                tools/tests/i2c_process.c src/sys/{process,ipc}.c -o "$tmp/process"
            "$tmp/process"
            echo "PASS I2C process inbox=$inbox pipelines=$pipes"
        done
    done
}

tiny() {
    local chip=$1 address
    avr-gcc -std=gnu11 -Isrc -mmcu="$chip" -DF_CPU=8000000UL -Os -Wall -Wextra -Werror \
        tools/tests/i2c_tiny.c -o "$tmp/tiny.elf"
    bash tools/lib/sketch_size.sh avr "$tmp/tiny.elf"
    address=$(avr-nm "$tmp/tiny.elf" | awk '$3 == "result" {print $1}')
    address=$((0x$address - 0x800000))
    "$sim" "$tmp/tiny.elf" -m "$chip" -f 8000000 --warp -b i2c_done \
        -w "$address:1:result" --max-steps 10000 --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
        { tail -12 "$tmp/log"; exit 1; }
    grep 'BREAKPOINT HIT: i2c_done' "$tmp/log"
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
        "${build[@]}" tools/tests/i2c_bench.ino -DI2C_BENCH_MODE="$mode"
        "$sim" "tools/out/i2c_bench-$chip.elf" "${args[@]}" --warp --run-ms 250 \
            --exit-on-uart '<DONE>' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
            { tail -12 "$tmp/log"; cat "$tmp/uart"; exit 1; }
        cat "$tmp/uart"
        echo
        grep -q '^PASS' "$tmp/uart"
        grep -q '<DONE>' "$tmp/uart"
    done

    "${build[@]}" examples/4-modules/37-i2c/37-i2c.ino
    "$sim" "tools/out/37-i2c-$chip.elf" "${args[@]}" --warp --run-ms 64 \
        --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
        { tail -12 "$tmp/log"; exit 1; }
    printf '24\xc2\xb0C\n' > "$tmp/expected"
    cmp "$tmp/expected" "$tmp/uart"
    echo "PASS shared register example $chip"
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
