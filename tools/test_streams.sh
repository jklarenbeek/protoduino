#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"

host() {
    local flags=(-O2 -Wall -Wextra -Werror -Isrc -Wno-comment -ffunction-sections)
    "${CC:-cc}" -std=gnu11 -O2 -Isrc -ffunction-sections -c src/lib/text/utf8.c -o "$tmp/utf8.o"
    local opt
    for opt in -DFIELD_CONF_DEPTH=1 -DFIELD_CONF_DEPTH=4 -DFIELD_CONF_JSON=0 \
               -DFIELD_CONF_KV=0 -DFIELD_CONF_CSV=0 -DNMEA_CONF_GAP_US=0; do
        "${CC:-cc}" -std=c99 -pedantic "${flags[@]}" "$opt" tools/tests/fields.c \
            "$tmp/utf8.o" -Wl,--gc-sections -o "$tmp/c"
        "$tmp/c"
        "${CXX:-c++}" -std=c++11 -pedantic "${flags[@]}" "$opt" -x c++ tools/tests/fields.c \
            -x none "$tmp/utf8.o" -Wl,--gc-sections -o "$tmp/cpp"
        "$tmp/cpp"
        echo "PASS stream C99 and C++11 $opt"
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
    for mode in 0000 1100 1110 0001 1111; do
        echo "== $chip KV CSV JSON NMEA $mode =="
        "${build[@]}" examples/5-systems/48-streams/48-streams.ino \
            -DFIELD_CONF_KV="${mode:0:1}" -DFIELD_CONF_CSV="${mode:1:1}" \
            -DFIELD_CONF_JSON="${mode:2:1}" -DSTREAM_NMEA="${mode:3:1}"
        "$sim" "tools/out/48-streams-$chip.elf" "${args[@]}" --warp --run-ms 450 \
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
