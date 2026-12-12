#!/usr/bin/env bash
# Host checks by default. Add avr and/or rp2 for firmware checks and timing.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
cc="${CC:-cc}"
flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -Wno-parentheses -Isrc -Isrc/sys)
if [[ "${SANITIZE:-0}" == 1 ]]; then
    flags+=(-fsanitize=address,undefined -fno-omit-frame-pointer)
fi
host() {
    "$cc" "${flags[@]}" "$@" tools/tests/utf8_scan.c src/lib/text/{utf8,rune16,rune32}.c -o "$tmp/scan"
    "$tmp/scan"
}
host -DUTF8_CONF_NATIVE=0
# Also exercise the aligned word scan on the host under sanitizers.
host -DUTF8_CONF_WORD_SCAN=1 -funsigned-char

sim="${PROTOSIM:-../protosim/bin/protosim}"
target() {
    local chip=$1 fixture=$2 native=$3
    local args=(--warp --uart0-out "$tmp/uart" --run-ms 450 --exit-on-uart '<DONE>')
    local source="tools/tests/$fixture.ino"
    if [[ "$chip" == atmega* ]]; then
        bash tools/build_sketch.sh "$chip" 16000000 "$source" "-DUTF8_CONF_NATIVE=$native"
        args+=(-m "$chip" -f 16000000)
    else
        bash tools/build_rp2.sh "$chip" "$source" "-DUTF8_CONF_NATIVE=$native"
    fi
    "$sim" "tools/out/$fixture-$chip.elf" "${args[@]}" > "$tmp/log" 2>&1 ||
        { tail -20 "$tmp/log"; exit 1; }
    cat "$tmp/uart"
    echo
    grep -q '^PASS' "$tmp/uart"
    grep -q '<DONE>' "$tmp/uart"
}
for arch in "$@"; do
    case "$arch" in
        avr) chips=(atmega328p) ;;
        rp2) chips=(rp2040 rp2350) ;;
        *) echo "usage: $0 [avr] [rp2]" >&2; exit 2 ;;
    esac
    for chip in "${chips[@]}"; do
        for native in 0 1; do
            echo "== $chip UTF8_CONF_NATIVE=$native =="
            target "$chip" utf8_target "$native"
            target "$chip" utf8_bench "$native"
        done
    done
done
