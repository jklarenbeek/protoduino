#!/usr/bin/env bash
# Simulated AVR ADC scheduler timing, shared ownership and the two pipelines.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"
demo=examples/4-modules/35-shared-adc/35-shared-adc.ino

tiny() {
    local chip=$1 address
    avr-gcc -std=gnu11 -Isrc -mmcu="$chip" -DF_CPU=8000000UL -Os -Wall -Wextra -Werror \
        tools/tests/adc_tiny.c -o "$tmp/tiny.elf"
    bash tools/lib/sketch_size.sh avr "$tmp/tiny.elf"
    address=$(avr-nm "$tmp/tiny.elf" | awk '$3 == "result" {print $1}')
    address=$((0x$address - 0x800000))
    "$sim" "$tmp/tiny.elf" -m "$chip" -f 8000000 --vcc 5000 --adc 3:2500 --warp \
        -b adc_done -w "$address:2:result" --max-steps 10000 --uart0-out "$tmp/uart" > "$tmp/log" 2>&1
    grep 'BREAKPOINT HIT: adc_done' "$tmp/log"
    grep -q 'size=2 = 0x01ff ' "$tmp/log"
    echo "PASS standalone ADC on $chip"
}

probe() {
    local chip=$1 test=$2
    shift 2
    bash tools/build_sketch.sh "$chip" 16000000 "tools/tests/$test.ino" "$@"
    "$sim" "tools/out/$test-$chip.elf" -m "$chip" --vcc 5000 --adc 3:2500 --adc 0:1000 \
        --warp --run-ms 350 --exit-on-uart '<DONE>' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
        { tail -12 "$tmp/log"; cat "$tmp/uart"; exit 1; }
    cat "$tmp/uart"
    echo
    grep -q '^PASS' "$tmp/uart"
}

example() {
    local chip=$1 pin=$2 volts=$3 high=$4
    shift 4
    "$sim" "tools/out/35-shared-adc-$chip.elf" "$@" --pin-log "$pin" --warp --run-ms 900 \
        --adc 0:500 --adc "0:$high@240" --adc 0:500@480 --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
        { tail -12 "$tmp/log"; exit 1; }
    printf '%sV\r\n' "$volts" "$volts" "$volts" > "$tmp/expected"
    cmp "$tmp/expected" "$tmp/uart"
    # RP2350 GPIO output is still experimental in Protosim.
    if [[ $chip == rp2350 ]]; then
        echo "PASS shared ADC voltage output on $chip (GPIO unchecked)"
        return
    fi
    awk -v pin="$pin" '
      $1 == "[PIN]" && index($2, pin "=") == 1 && $4 >= 200 {
        if ($4 >= 240 && $4 < 260) first=$2
        if ($4 >= 480 && $4 < 500) second=$2
        count++
      }
      END { exit !(count == 2 && first != "" && second != "" && first != second) }
    ' "$tmp/log" || { cat "$tmp/log"; exit 1; }
    echo "PASS shared ADC example on $chip"
}

if (($# == 0)); then set -- avr; fi
for arch in "$@"; do
    case "$arch" in
        avr)
            for chip in attiny25 attiny45 attiny85; do tiny "$chip"; done
            for chip in atmega328p atmega2560; do
                probe "$chip" adc
                probe "$chip" adc -DADC_CONF_ASYNC=1
                for inbox in 0 1; do
                    probe "$chip" adc_shared -DPROCESS_CONF_EVENT_INBOX=$inbox
                done
                bash tools/build_sketch.sh "$chip" 16000000 "$demo"
                pin=B5
                if [[ $chip == atmega2560 ]]; then pin=B7; fi
                example "$chip" "$pin" 5.0 4500 -m "$chip" --vcc 5000
            done ;;
        rp2)
            for chip in rp2040 rp2350; do
                bash tools/build_rp2.sh "$chip" "$demo"
                example "$chip" GP25 3.3 3000 --adc 3:1100
            done ;;
        *) echo "usage: $0 [avr] [rp2]" >&2; exit 2 ;;
    esac
done
