#!/usr/bin/env bash
# A single 80-byte burst must outlive the UART ring without a scheduler tick.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"
python3 - > "$tmp/expected" <<'PY'
import sys
sample = "xé水🌱".encode("utf-8") + b"\x00\xff"
sys.stdout.buffer.write((sample + b"abcd") * 4 + sample + b"DONE")
PY

check() {
    local chip=$1 mode=$2
    shift 2
    local sketch=tools/tests/serial_tx.ino elf=tools/out/serial_tx-$chip.elf
    local args=(--warp --run-ms 150 --uart0-out "$tmp/out")
    if [[ $chip == atmega* ]]; then
        bash tools/build_sketch.sh "$chip" 16000000 "$sketch" "$@"
        args+=(-m "$chip" -f 16000000)
    else
        bash tools/build_rp2.sh "$chip" "$sketch" "$@"
    fi
    echo "== $chip $mode =="
    for stop in done idle; do
        local extra=()
        if [[ $stop == done ]]; then extra=(--exit-on-uart DONE); fi
        "$sim" "$elf" "${args[@]}" "${extra[@]}" > "$tmp/$stop" 2>&1 ||
            { tail "$tmp/$stop"; wc -c "$tmp/out"; exit 1; }
        cmp "$tmp/expected" "$tmp/out"
        grep -F '[SLEEP]' "$tmp/$stop"
    done
    # Compare CPU time at the last byte with CPU time after the quiet
    # interval. Leave room for a final empty interrupt on the AVR.
    awk '/^\[SLEEP\]/ { awake[++n] = $(NF-1); elapsed[n] = $5 }
         END { exit !(n == 2 && elapsed[2] - elapsed[1] >= 20 &&
                      awake[2] - awake[1] < 0.25) }' "$tmp/done" "$tmp/idle" ||
        { echo "FAIL CPU stayed awake after TX" >&2; exit 1; }
    echo "PASS $chip $mode, directed event on turn one, exact output and idle"
}

check_remote() {
    local chip=$1 ratio
    bash tools/build_rp2.sh "$chip" examples/8-multicore/60-two-cores/60-two-cores.ino -DPROCESS_CONF_CORES=2
    # The oversized write must leave no prefix behind. The remote
    # filter capitalises ASCII only and shares the shell's terminal.
    printf '> join upper serial:0\r\nok\r\n> write upper abcdefgh\r\n?\r\n> write upper héllo\r\nok\r\n> HéLLO' > "$tmp/reply"
    for ratio in 1:1 1:3 3:1; do
        "$sim" "tools/out/60-two-cores-$chip.elf" --core-skew "$ratio" --warp --run-ms 110 \
            --uart0-in $'join upper serial:0\rwrite upper abcdefgh\rwrite upper héllo\r' \
            --uart0-out "$tmp/out" > "$tmp/remote" 2>&1 || { tail "$tmp/remote"; exit 1; }
        cmp "$tmp/reply" "$tmp/out"
        echo "PASS $chip $ratio, complete prompt before remote UTF-8 output"
    done
}

for arch in "${@:-avr}"; do
    case $arch in
        avr) chips=(atmega328p atmega2560) ;;
        rp2) chips=(rp2040 rp2350) ;;
        *) echo "usage: $0 [avr] [rp2]" >&2; exit 2 ;;
    esac
    for chip in "${chips[@]}"; do
        check "$chip" default
        check "$chip" full -DSERIAL_TX_BUFFER_SIZE=8 -DTEST_SERIAL_PREFILL=1 -DIPC_CONF_FAST_BYTE=0
        check "$chip" single -DSERIAL_TX_BUFFER_SIZE=2
        if [[ $arch == rp2 ]]; then check_remote "$chip"; fi
    done
done
