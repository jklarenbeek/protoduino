#!/usr/bin/env bash
# Compare the byte curve and fixed-point controller. Pass host avr rp2 for all.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"

host() {
    local flags=(-O2 -Wall -Wextra -Werror -Isrc)
    "${CC:-cc}" -std=c99 -pedantic "${flags[@]}" tools/tests/pi_control.c -o "$tmp/c"
    "$tmp/c"
    "${CXX:-c++}" -std=c++11 -x c++ -pedantic "${flags[@]}" tools/tests/pi_control.c -o "$tmp/cpp"
    "$tmp/cpp"
    echo "PASS fixed-point limits and reference traces in C99 and C++11"
    local inbox
    for inbox in 0 1; do
        "${CC:-cc}" -std=gnu11 "${flags[@]}" -Isrc/sys -Wno-comment -Wno-implicit-fallthrough \
            -DPROCESS_CONF_EVENT_INBOX="$inbox" tools/tests/pi_process.c \
            src/sys/{process,ipc}.c -o "$tmp/process"
        "$tmp/process"
        echo "PASS PI process backpressure, wrap and restart inbox=$inbox"
    done
}

tiny() {
    local chip=$1 mode address expected
    for mode in 0 1; do
        echo "== $chip PI=$mode =="
        avr-gcc -std=gnu11 -Isrc -Isrc/sys -mmcu="$chip" -DF_CPU=8000000UL -Os \
            -Wall -Wextra -Werror -Wno-comment -Wno-implicit-fallthrough \
            -ffunction-sections -fdata-sections -Wl,--gc-sections \
            -DPI_BENCH_ENABLED="$mode" tools/tests/pi_tiny.c -o "$tmp/tiny.elf"
        bash tools/lib/sketch_size.sh avr "$tmp/tiny.elf"
        address=$(avr-nm "$tmp/tiny.elf" | awk '$3 == "result" {print $1}')
        address=$((0x$address - 0x800000))
        "$sim" "$tmp/tiny.elf" -m "$chip" -f 8000000 --warp -b pi_done \
            -w "$address:2:result" --max-steps 60000 --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
            { tail -12 "$tmp/log"; exit 1; }
        expected=9216
        if ((mode)); then expected=62498; fi
        grep 'BREAKPOINT HIT: pi_done' "$tmp/log"
        grep -q "size=2 = .* ($expected)" "$tmp/log" || { tail -12 "$tmp/log"; exit 1; }
        echo "PASS standalone $chip PI=$mode"
    done
}

board() {
    local chip=$1 mode
    local build args=()
    if [[ $chip == atmega* ]]; then
        build=(bash tools/build_sketch.sh "$chip" 16000000)
        args=(-m "$chip" -f 16000000)
    else
        build=(bash tools/build_rp2.sh "$chip")
    fi
    for mode in 0 1; do
        echo "== $chip PI=$mode =="
        "${build[@]}" tools/tests/pi_bench.ino -DPI_BENCH_ENABLED="$mode"
        if [[ $chip == rp* ]]; then
            arm-none-eabi-nm "tools/out/pi_bench-$chip.elf" > "$tmp/symbols"
            if grep -E ' (__aeabi_uldivmod|__udivmoddi4)$' "$tmp/symbols"; then
                echo "unexpected 64-bit divide in $chip benchmark" >&2
                exit 1
            fi
        fi
        "$sim" "tools/out/pi_bench-$chip.elf" "${args[@]}" --warp --run-ms 500 \
            --exit-on-uart '<DONE>' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
            { tail -12 "$tmp/log"; cat "$tmp/uart"; exit 1; }
        cat "$tmp/uart"
        echo
        grep -q '^PASS' "$tmp/uart"
        grep -q '<DONE>' "$tmp/uart"
    done
    "${build[@]}" examples/4-modules/39a-pi/39a-pi.ino
    "$sim" "tools/out/39a-pi-$chip.elf" "${args[@]}" --warp --run-ms 160 \
        --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 || { tail -12 "$tmp/log"; exit 1; }
    printf '%03d\r\n' 16 17 20 24 32 200 200 16 4 0 0 8 > "$tmp/expected"
    cmp "$tmp/expected" "$tmp/uart" || { cat "$tmp/uart"; exit 1; }
    echo "PASS cooling trace $chip"
}

if (($# == 0)); then set -- host; fi
for target in "$@"; do
    case "$target" in
        host) host ;;
        avr)
            for chip in attiny25 attiny45 attiny85; do tiny "$chip"; done
            board atmega328p
            board atmega2560 ;;
        rp2) board rp2040; board rp2350 ;;
        *) echo "usage: $0 [host] [avr] [rp2]" >&2; exit 2 ;;
    esac
done
