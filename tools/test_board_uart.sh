#!/usr/bin/env bash
# Build the same test image for the board and simulator. Never flash a device.
set -euo pipefail
cd "$(dirname "$0")/.."
sim="${PROTOSIM:-../protosim/bin/protosim}"
out=tools/out
mkdir -p "$out"
read -r -a rates <<< "${BOARD_RATES:-9600 115200 1000000}"
((${#rates[@]})) || exit 2
board() {
    local chip=$1 speed peer=0 first= stem args=() build=()
    if [[ $chip == atmega2560 ]]; then
        build=(bash tools/build_sketch.sh "$chip" 16000000)
        args=(-m "$chip" -f 16000000)
    else
        build=(bash tools/build_rp2.sh "$chip")
        peer="${BOARD_PEER:-1}"
        [[ $peer == 0 || $peer == 1 ]] || exit 2
    fi
    for speed in "${rates[@]}"; do
        [[ $speed =~ ^[1-9][0-9]{0,6}$ ]] && ((speed >= 4800 && speed <= 1000000)) ||
            { echo "Use 4800–1000000 baud" >&2; exit 2; }
        stem="$out/board_uart-$chip-$speed-p$peer"
        "${build[@]}" tools/tests/board_uart.ino -DTUI_RENDER_MODE=TUI_RENDER_BUFFERED \
            -DTUI_MAX_ELEMENTS=8 -DBOARD_BAUD="$speed" -DBOARD_PEER="$peer"
        mv "$out/board_uart-$chip.elf" "$stem.elf"
        "$sim" "$stem.elf" "${args[@]}" --warp --run-ms 4000 --exit-on-uart '<DONE>' \
            --uart0-out "$stem.bin" > "$stem.log" 2>&1 || { tail "$stem.log"; exit 1; }
        node tools/vt-compare.mjs 12 40 "$stem.bin" ${first:+"$first"} \
            --frames ABC --budget A=800 --budget B=0 --budget C=15
        python3 tools/board_uart.py "$stem.bin" --chip "$chip" --baud "$speed" --peer "$peer"
        first=${first:-$stem.bin}
    done
}
for target in "${@:-avr}"; do
    case "$target" in
        host) python3 -B tools/tests/test_board_uart.py ;;
        avr|atmega2560) board atmega2560 ;;
        rp2) board rp2040; board rp2350 ;;
        rp2040|rp2350) board "$target" ;;
        *) echo "Use host, avr, rp2, atmega2560, rp2040 or rp2350" >&2; exit 2 ;;
    esac
done
