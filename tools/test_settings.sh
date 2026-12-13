#!/usr/bin/env bash
# Host byte-fault tests by default. Add avr for Protosim and port.mjs.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"

host() {
    local flags=(-O2 -Wall -Wextra -Werror -pedantic -Isrc)
    "${CC:-cc}" -std=c99 "${flags[@]}" tools/tests/settings.c -o "$tmp/c"
    "$tmp/c"
    "${CXX:-c++}" -std=c++11 -x c++ "${flags[@]}" tools/tests/settings.c -o "$tmp/cpp"
    "$tmp/cpp"
    echo "PASS C99 and C++11 torn bytes, busy storage, cancellation, CRC and wrap"
}

resets() {
    local previous cut address
    for previous in 0 1 2; do
        for cut in {0..7}; do
            avr-gcc -std=gnu11 -Isrc -Isrc/sys -mmcu=atmega328p -DF_CPU=16000000UL -Os \
                -Wall -Wextra -Werror -DPREVIOUS="$previous" -DCUT="$cut" \
                tools/tests/settings_reset.c -o "$tmp/cut.elf"
            address=$(avr-nm "$tmp/cut.elf" | awk '$3 == "result" {print $1}')
            "$sim" "$tmp/cut.elf" -m atmega328p -f 16000000 --warp --reset-at 2:brownout \
                -b stopped -b recovered -w "$((0x$address - 0x800000)):1:result" \
                --run-ms 4 --uart0-out "$tmp/uart" > "$tmp/log" 2>&1
            if ! grep -q 'BREAKPOINT HIT: stopped' "$tmp/log" ||
               ! grep -q 'BREAKPOINT HIT: recovered' "$tmp/log" ||
               ! grep -q 'size=1 = 0x01 ' "$tmp/log"; then
                echo "FAIL previous=$previous cut=$cut"
                cat "$tmp/log"
                exit 1
            fi
        done
        echo "PASS 8 ATmega328P brown-out resets after $previous prior commits"
    done
}

timing() {
    local chip mode
    for chip in atmega328p atmega2560; do
        for mode in 0 1; do
            echo "== $chip recoverable=$mode =="
            bash tools/build_sketch.sh "$chip" 16000000 tools/tests/settings_bench.ino \
                -DSETTINGS_CONF_RECOVERABLE="$mode"
            "$sim" "tools/out/settings_bench-$chip.elf" -m "$chip" -f 16000000 --warp \
                --run-ms 500 --exit-on-uart '<DONE>' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
                { tail -12 "$tmp/log"; exit 1; }
            cat "$tmp/uart"
            echo
            grep -q '^PASS' "$tmp/uart"
        done
    done
}

port_checks() {
    local elf=tools/out/44-settings-atmega328p.elf mode
    local build=(bash tools/build_sketch.sh atmega328p 16000000 examples/5-systems/44-settings/44-settings.ino)
    local port=(node tools/port.mjs "$elf" --sim "$sim $elf -m atmega328p -f 16000000 --warp")
    "${build[@]}" -DPORT_CONF_LEVEL=1
    "${port[@]}" "raw S 1 0 55" "expect:status 1" "raw s 3 0" "expect:status 0 0a 5a 01"
    for mode in 0 1; do
        "${build[@]}" -DSETTINGS_CONF_RECOVERABLE="$mode"
        "${port[@]}" settings "expect:on          10" \
            "set on 77" expect:ok "set enabled 0" expect:ok "set off 17" expect:ok power \
            settings "expect:on          77" settings "expect:off         17" settings "expect:enabled      0"
    done
    "${port[@]}" "raw e 1 32 0" "expect:status 3" "raw S 1 3 55" "expect:status 3" \
        "raw S 2 0 55" "expect:status 3" "raw s 2 2" "expect:status 3" \
        "raw s 3 0" "expect:status 0 0a 5a 01"
    echo "PASS port permissions, bounds and power cycle with both layouts"
}

tiny() {
    local pair sketch key elf expected
    for pair in 51-keeper:timeout 52-sentinel:period 53-regulator:period; do
        sketch=${pair%:*}
        key=${pair#*:}
        bash tools/build_sketch.sh attiny85 8000000 "examples/6-attiny/$sketch/$sketch.ino" \
            -DSETTINGS_CONF_RECOVERABLE=1
        elf="tools/out/$sketch-attiny85.elf"
        printf -v expected '%-10s %3d' "$key" 9
        node tools/port.mjs "$elf" --sim "$sim $elf -m attiny85 -f 8000000 --soft-uart B0,B1,9600 --warp" \
            "set $key 9" expect:ok power settings "expect:$expected"
    done
    echo "PASS ATtiny85 two-pin port and power cycle for all three appliances"
}

if (($# == 0)); then set -- host; fi
for suite in "$@"; do
    case "$suite" in
        host) host ;;
        avr) resets; timing; port_checks; tiny ;;
        *) echo "usage: $0 [host] [avr]" >&2; exit 2 ;;
    esac
done
