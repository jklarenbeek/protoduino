#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"
host() {
    local n calibration
    for n in 1 7 16 128; do
        for calibration in 0 1; do
            local flags=(-Isrc -O2 -Wall -Wextra -Werror -pedantic -DSHT3X_CONF_CALIBRATION=$calibration
                         -DSSD1306_CONF_CHUNK=$n tools/tests/peripherals.c -o "$tmp/host")
            "${CC:-cc}" -std=c99 "${flags[@]}"
            "$tmp/host"
            "${CXX:-c++}" -x c++ -std=c++11 "${flags[@]}"
            "$tmp/host"
        done
        echo "PASS shared clients C and C++ chunk=$n"
    done
}
board() {
    local chip=$1 build args=() mode
    if [[ $chip == atmega* ]]; then
        build=(bash tools/build_sketch.sh "$chip" 16000000)
        args=(-m "$chip" -f 16000000)
    else
        build=(bash tools/build_rp2.sh "$chip")
    fi
    for mode in 00 10 01 11; do
        echo "== $chip sensor/display=$mode =="
        "${build[@]}" examples/5-systems/47-environment/47-environment.ino \
            -DENV_SENSOR="${mode:0:1}" -DENV_DISPLAY="${mode:1:1}"
        "$sim" "tools/out/47-environment-$chip.elf" "${args[@]}" --warp --run-ms 1500 \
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
