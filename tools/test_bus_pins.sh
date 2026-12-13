#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"
host() {
    local clear
    for clear in 0 1; do
        local flags=(-O2 -Wall -Wextra -Werror -pedantic -Isrc -DI2C_SOFT_CONF_CLEAR=$clear
                     tools/tests/i2c_soft.c -o "$tmp/soft")
        "${CC:-cc}" -std=c99 "${flags[@]}"
        "$tmp/soft"
        "${CXX:-c++}" -x c++ -std=c++11 "${flags[@]}"
        "$tmp/soft"
        echo "PASS GPIO I2C recovery=$clear"
    done
}
board() {
    local chip=$1 build args=() mode modes=(0 1 2)
    if [[ $chip == atmega* ]]; then
        build=(bash tools/build_sketch.sh "$chip" 16000000)
        args=(-m "$chip" -f 16000000)
    else
        build=(bash tools/build_rp2.sh "$chip")
    fi
    for mode in "${modes[@]}"; do
        echo "== $chip mode $mode =="
        local demo=examples/2-library/14-bus-pins/14-bus-pins.ino
        if ((mode)); then "${build[@]}" "$demo" -DBUS_PINS="$mode"; fi
        "${build[@]}" "$demo" -DBUS_PINS="$mode" -DBUS_FIXTURE=1
        "$sim" "tools/out/14-bus-pins-$chip.elf" "${args[@]}" --warp --run-ms 300 \
            --exit-on-uart '<DONE>' --uart0-out "$tmp/out" > "$tmp/log" 2>&1 ||
            { tail "$tmp/log"; cat "$tmp/out"; exit 1; }
        cat "$tmp/out"
        echo
        grep -q '^PASS' "$tmp/out"
    done
}
for target in "${@:-host}"; do
    case "$target" in
        host) host ;;
        avr) board atmega328p; board atmega2560 ;;
        rp2) board rp2040; board rp2350 ;;
        *) exit 2 ;;
    esac
done
