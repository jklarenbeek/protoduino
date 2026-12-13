#!/usr/bin/env bash
# Compare the same flash-only recognizer and real pipe dispatches.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"
flags=(-DREGEX_CONF_ENABLED=1 -DREGEX_CONF_COMPILE=0 -DREGEX_CONF_SEARCH=0 -DREGEX_CONF_MAX_STATES=11)
cp tools/tests/regex_bench.ino "$tmp/"
pattern='^T=-?[0-9]+°C$'
tools/regexc temperature "$pattern" > "$tmp/nfa.h"
tools/regexc --dfa --max-bytes 113 temperature "$pattern" > "$tmp/sparse.h"
tools/regexc --dfa temperature "$pattern" > "$tmp/direct.h"

if (($# == 0)); then set -- avr; fi
for suite in "$@"; do
    case "$suite" in
        avr) chips=(atmega328p atmega2560) ;;
        rp2) chips=(rp2040 rp2350) ;;
        *) echo "usage: $0 [avr] [rp2]" >&2; exit 2 ;;
    esac
    for chip in "${chips[@]}"; do
        for mode in nfa sparse direct direct-only; do
            echo "== $chip $mode =="
            cp "$tmp/${mode%-only}.h" "$tmp/temperature.h"
            dfa=1
            if [[ $mode == nfa ]]; then dfa=0; fi
            opts=("$tmp/regex_bench.ino" "${flags[@]}" "-DREGEX_CONF_DFA=$dfa")
            if [[ $mode == direct-only ]]; then opts+=(-DREGEX_CONF_DFA_SPARSE=0); fi
            args=(--warp --uart0-out "$tmp/uart" --run-ms 450 --exit-on-uart '<DONE>')
            case "$chip" in
                atmega*)
                    bash tools/build_sketch.sh "$chip" 16000000 "${opts[@]}"
                    args+=(-m "$chip" -f 16000000) ;;
                rp*) bash tools/build_rp2.sh "$chip" "${opts[@]}" ;;
            esac
            "$sim" "tools/out/regex_bench-$chip.elf" "${args[@]}" > "$tmp/log" 2>&1 ||
                { tail -12 "$tmp/log"; cat "$tmp/uart"; exit 1; }
            cat "$tmp/uart"
            echo
            grep -q '^PASS' "$tmp/uart"
            grep -q '<DONE>' "$tmp/uart"
        done
    done
done
