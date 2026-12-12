#!/usr/bin/env bash
# Host checks, plus optional firmware checks under Protosim.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
flags=(-std=gnu11 -Isrc -Isrc/sys -O2 -Wall -Wextra -Werror -Wno-comment -Wno-implicit-fallthrough)
for inbox in 0 1; do
    for mode in default compact; do
        options=(-DPROCESS_CONF_EVENT_INBOX="$inbox")
        if [[ "$mode" == compact ]]; then
            options+=(-DPROCESS_CONF_NO_PROCESS_NAMES=1 -DPROCESS_CONF_PIPELINES=0
                      -DPROCESS_CONF_EVENT_QUEUE_SIZE=9 -DPROCESS_CONF_INBOX_SIZE=2
                      '-DLC_INCLUDE="lc-counter.h"')
        fi
        echo "== $mode inbox=$inbox =="
        "${CC:-cc}" "${flags[@]}" "${options[@]}" tools/tests/process_lifecycle.c \
            src/sys/{process,ipc}.c -o "$tmp/lifecycle"
        "$tmp/lifecycle"
    done
done

sim="${PROTOSIM:-../protosim/bin/protosim}"
sketch=tools/tests/process_turns.ino
check() {
    local chip=$1
    shift
    "$sim" "tools/out/process_turns-$chip.elf" "$@" --warp --run-ms 350 \
        --exit-on-uart '<DONE>' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
        { tail -20 "$tmp/log"; cat "$tmp/uart"; exit 1; }
    cat "$tmp/uart"
    echo
    grep -q '^PASS' "$tmp/uart"
    grep -q '<DONE>' "$tmp/uart"
}

for arch in "$@"; do
    case "$arch" in
        avr)
            bash tools/build_sketch.sh atmega328p 16000000 "$sketch" -DTEST_PIPE_TURNS=1
            check atmega328p -m atmega328p
            for inbox in 0 1; do
                bash tools/build_sketch.sh atmega328p 16000000 "$sketch" -DPROCESS_CONF_EVENT_INBOX=$inbox
                check atmega328p -m atmega328p
            done ;;
        rp2)
            for chip in rp2040 rp2350; do
                bash tools/build_rp2.sh "$chip" "$sketch" -DTEST_PIPE_TURNS=1
                check "$chip"
                bash tools/build_rp2.sh "$chip" "$sketch"
                check "$chip"
            done
            for inbox in 0 1; do
                bash tools/build_rp2.sh rp2040 "$sketch" -DPROCESS_CONF_CORES=2 -DPROCESS_CONF_EVENT_INBOX=$inbox
                for skew in 1:1 1:13 13:1 1:64 64:1; do
                    echo "== remote destroy inbox=$inbox skew=$skew =="
                    check rp2040 --core-skew "$skew"
                done
            done ;;
        # Focused reproduction for the M33 paired-store regression.
        rp2350-pipe)
            bash tools/build_rp2.sh rp2350 "$sketch" -DTEST_PIPE_TURNS=1
            check rp2350 ;;
        *) echo "usage: $0 [avr] [rp2] [rp2350-pipe]" >&2; exit 2 ;;
    esac
done
