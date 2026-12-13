#!/usr/bin/env bash
# Build the physical harness and a separate simulator control. Never flash.
set -euo pipefail
cd "$(dirname "$0")/.."
out=tools/out
sim=${PROTOSIM:-../protosim/bin/protosim}
read -r -a modes <<< "${BOARD_MODES:-1 2 3}"
(( ${#modes[@]} )) || exit 2
board() {
    local chip=$1 mode tag name args=() build=() flags=()
    if [[ $chip == atmega* ]]; then
        build=(bash tools/build_sketch.sh "$chip" 16000000)
        args=(-m "$chip" -f 16000000)
    else
        build=(bash tools/build_rp2.sh "$chip")
    fi
    for mode in "${modes[@]}"; do
        case "$mode" in
            1) tag=I2C ;;
            2) tag=SPI ;;
            3) tag=GPIO ;;
            *) echo "Use BOARD_MODES='1 2 3'" >&2; exit 2 ;;
        esac
        name=$out/board_bus-$chip-$tag
        flags=(-DBOARD_BUS="$mode")
        if [[ $mode == 2 && -n ${BOARD_CANCEL_US:-} ]]; then
            [[ $BOARD_CANCEL_US =~ ^[0-9]{1,2}$ ]] || exit 2
            flags+=(-DBOARD_CANCEL_US="$BOARD_CANCEL_US")
        fi
        echo "== $chip $tag pins =="
        "${build[@]}" tools/tests/board_bus.ino "${flags[@]}"
        mv "$out/board_bus-$chip.elf" "$name-pins.elf"
        echo "== $chip $tag model =="
        "${build[@]}" tools/tests/board_bus.ino "${flags[@]}" -DBOARD_MODEL=1
        mv "$out/board_bus-$chip.elf" "$name-model.elf"
        "$sim" "$name-model.elf" "${args[@]}" --warp --run-ms 700 --exit-on-uart '<DONE>' \
            --uart0-out "$name-model.bin" > "$name-model.log" 2>&1 ||
            { tail "$name-model.log"; exit 1; }
        cat "$name-model.bin"
        echo
        grep -q "^MODEL $chip $tag " "$name-model.bin"
        grep -q '^PASS' "$name-model.bin"
    done
}
for target in "${@:-host}"; do
    case "$target" in
        host) python3 -B tools/tests/test_board_trace.py ;;
        avr) board atmega328p; board atmega2560 ;;
        rp2) board rp2040; board rp2350 ;;
        atmega328p|atmega2560|rp2040|rp2350) board "$target" ;;
        *) echo "Use host, avr, rp2 or a supported chip" >&2; exit 2 ;;
    esac
done
