#!/usr/bin/env bash
# Host checks by default. Pass host avr rp2 for all target measurements.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"

host() {
    local flags=(-O2 -Wall -Wextra -Werror -Isrc -Wno-comment)
    "${CC:-cc}" -std=c99 -pedantic "${flags[@]}" tools/tests/records.c -o "$tmp/c"
    "$tmp/c"
    "${CXX:-c++}" -std=c++11 -pedantic -x c++ "${flags[@]}" tools/tests/records.c -o "$tmp/cpp"
    "$tmp/cpp"
    echo "PASS records C99 and C++11"
    for fast in 0 1; do
        "${CC:-cc}" -std=gnu11 "${flags[@]}" -Isrc/sys -DTEST_RECORD_PIPE -DIPC_CONF_FAST_BYTE="$fast" \
            tools/tests/records.c src/sys/ipc.c -o "$tmp/ring"
        "$tmp/ring"
        echo "PASS records ring sizes 2..11, fast byte=$fast"
    done
}

tiny() {
    local chip=$1 address
    avr-gcc -std=gnu11 -Isrc -mmcu="$chip" -DF_CPU=8000000UL -Os -Wall -Wextra -Werror \
        tools/tests/records_tiny.c -o "$tmp/tiny.elf"
    bash tools/lib/sketch_size.sh avr "$tmp/tiny.elf"
    address=$(avr-nm "$tmp/tiny.elf" | awk '$3 == "result" {print $1}')
    address=$((0x$address - 0x800000))
    "$sim" "$tmp/tiny.elf" -m "$chip" -f 8000000 --warp -b records_done \
        -w "$address:1:result" --max-steps 10000 --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
        { tail -12 "$tmp/log"; exit 1; }
    grep -q 'BREAKPOINT HIT: records_done' "$tmp/log"
    grep -q 'size=1 = 0x02 ' "$tmp/log"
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
    for mode in 0 1; do
        echo "== $chip reader=$mode =="
        "${build[@]}" tools/tests/records_bench.ino -DRECORDS_BENCH_ENABLED="$mode"
        "$sim" "tools/out/records_bench-$chip.elf" "${args[@]}" --warp --run-ms 250 \
            --exit-on-uart '<DONE>' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
            { tail -12 "$tmp/log"; exit 1; }
        cat "$tmp/uart"
        echo
        grep -q '^PASS' "$tmp/uart"
        grep -q '<DONE>' "$tmp/uart"
    done

    "${build[@]}" examples/4-modules/39-records/39-records.ino
    printf '\r\n🌍\r\nA\x00B\nabc\rx\r\n12345678\r\n123456789\n\xf0\x9f\r\nok\n' > "$tmp/input"
    "$sim" "tools/out/39-records-$chip.elf" "${args[@]}" --warp --run-ms 250 \
        --uart0-in-file "$tmp/input" --uart0-baud 9600 --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
        { tail -12 "$tmp/log"; exit 1; }
    printf '04358+!2' | cmp - "$tmp/uart"
    echo "PASS serial records $chip"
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
