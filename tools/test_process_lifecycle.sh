#!/usr/bin/env bash
# Host checks, plus optional firmware checks under Protosim.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
flags=(-std=gnu11 -Isrc -Isrc/sys -O2 -Wall -Wextra -Werror -Wno-comment -Wno-implicit-fallthrough)
for inbox in 0 1; do
    for mode in default compact 255 256; do
        options=(-DPROCESS_CONF_EVENT_INBOX="$inbox")
        if [[ "$mode" == compact ]]; then
            options+=(-DPROCESS_CONF_NO_PROCESS_NAMES=1 -DPROCESS_CONF_PIPELINES=0
                      -DPROCESS_CONF_EVENT_QUEUE_SIZE=9 -DPROCESS_CONF_INBOX_SIZE=2
                      '-DLC_INCLUDE="lc-counter.h"')
        elif [[ "$mode" != default ]]; then
            options+=(-DPROCESS_CONF_EVENT_QUEUE_SIZE="$mode" -DPROCESS_CONF_INBOX_SIZE="$mode"
                      -DPROCESS_CONF_MAILBOX_SIZE="$mode")
        fi
        echo "== $mode inbox=$inbox =="
        "${CC:-cc}" "${flags[@]}" "${options[@]}" tools/tests/process_lifecycle.c \
            src/sys/{process,ipc}.c -o "$tmp/lifecycle"
        "$tmp/lifecycle"
        "${CC:-cc}" "${flags[@]}" "${options[@]}" tools/tests/process_publish.c -o "$tmp/publish"
        "$tmp/publish"
    done
done

# Invalid depths used to truncate byte indices and stall wrapped unlink.
for ring in EVENT_QUEUE INBOX MAILBOX; do
    name=PROCESS_CONF_${ring}_SIZE
    for size in 0 257; do
        if "${CC:-cc}" "${flags[@]}" -fsyntax-only -DPROCESS_CONF_EVENT_INBOX=1 \
            "-D$name=$size" tools/tests/process_publish.c > "$tmp/error" 2>&1; then
            echo "unexpectedly accepted $name=$size" >&2
            exit 1
        fi
        grep -Fq "$name must be 1..256" "$tmp/error" || { cat "$tmp/error"; exit 1; }
        echo "PASS rejected $name=$size"
    done
done

sim="${PROTOSIM:-../protosim/bin/protosim}"
check() {
    local chip=$1 name=${sketch##*/}
    shift
    "$sim" "tools/out/${name%.ino}-$chip.elf" "$@" --warp --run-ms 350 \
        --exit-on-uart '<DONE>' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
        { tail -20 "$tmp/log"; cat "$tmp/uart"; exit 1; }
    cat "$tmp/uart"
    echo
    grep -q '^PASS' "$tmp/uart"
    grep -q '<DONE>' "$tmp/uart"
}

# Exercise the documented PROCESS_INSTANCE startup and its first pipe wake.
basic() {
    local chip=$1 demo=examples/3-processes/20-process-basic/20-process-basic.ino
    local args=()
    if [[ "$chip" == atmega328p ]]; then
        bash tools/build_sketch.sh "$chip" 16000000 "$demo"
        args=(-m "$chip")
    else
        bash tools/build_rp2.sh "$chip" "$demo"
    fi
    "$sim" "tools/out/20-process-basic-$chip.elf" "${args[@]}" --warp --run-ms 350 \
        --uart0-in $'hello\r' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1
    printf 'shell> hello\r\nCommand: hello\r\nshell> ' > "$tmp/expected"
    cmp "$tmp/expected" "$tmp/uart"
    echo "PASS process shell on $chip"
}

for arch in "$@"; do
    case "$arch" in
        avr)
            basic atmega328p
            # The normal sketch build suppresses warnings. Check the
            # catch-all fallback on a 16-bit C++ target with warnings on.
            avr-g++ -std=gnu++11 -mmcu=atmega328p -DF_CPU=16000000UL -Isrc -Isrc/sys \
                -include tools/core/core.h -DTEST_RAISE_TURNS=1 '-DLC_INCLUDE="lc-counter.h"' \
                -Wall -Wextra -Werror -Wno-comment -Wno-implicit-fallthrough \
                -fsyntax-only -x c++ tools/tests/process_turns.ino
            echo "PASS process errors with AVR C++ and counter continuations"
            OUT="$tmp" boot/build.sh page atmega328p default -DBOOT_CONF_PAGE_SERVICE=1
            for inbox in 0 1; do
                sketch=tools/tests/process_slot.ino
                bash tools/build_sketch.sh atmega328p 16000000 "$sketch" -DPROCESS_CONF_EVENT_INBOX=$inbox
                node tools/module.mjs tools/out/process_slot-atmega328p.elf tools/tests/slot_probe.h 0 \
                    -DPROCESS_CONF_EVENT_INBOX=$inbox -o "$tmp/probe.elf"
                avr-objcopy -j .text -O binary "$tmp/probe.elf" "$tmp/slot.bin"
                avr-objcopy --add-section .slot="$tmp/slot.bin" --set-section-flags .slot=alloc,load,readonly,code \
                    --change-section-address .slot=0x6000 -O ihex "$tmp/page.elf" "$tmp/overlay.hex"
                check atmega328p -m atmega328p --bootloader "$tmp/overlay.hex" --reset-vector 0
            done
            for chip in atmega328p atmega2560; do
                sketch=tools/tests/process_poll_irq.ino
                bash tools/build_sketch.sh "$chip" 16000000 "$sketch"
                check "$chip" -m "$chip" -f 16000000
                sketch=tools/tests/process_turns.ino
                bash tools/build_sketch.sh "$chip" 16000000 "$sketch" -DTEST_RAISE_TURNS=1
                check "$chip" -m "$chip" -f 16000000
            done
            sketch=tools/tests/process_turns.ino
            bash tools/build_sketch.sh atmega328p 16000000 "$sketch" -DTEST_PIPE_TURNS=1
            check atmega328p -m atmega328p
            bash tools/build_sketch.sh atmega328p 16000000 "$sketch" -DTEST_STARTUP_TURNS=1
            check atmega328p -m atmega328p
            for inbox in 0 1; do
                bash tools/build_sketch.sh atmega328p 16000000 "$sketch" -DPROCESS_CONF_EVENT_INBOX=$inbox
                check atmega328p -m atmega328p
            done ;;
        rp2)
            sketch=tools/tests/process_turns.ino
            for chip in rp2040 rp2350; do
                basic "$chip"
                bash tools/build_rp2.sh "$chip" "$sketch" -DTEST_PIPE_TURNS=1
                check "$chip"
                bash tools/build_rp2.sh "$chip" "$sketch" -DTEST_STARTUP_TURNS=1
                check "$chip"
                bash tools/build_rp2.sh "$chip" "$sketch" -DTEST_RAISE_TURNS=1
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
            done
            sketch=tools/tests/process_mail.ino
            for chip in rp2040 rp2350; do
                config=(-DPROCESS_CONF_CORES=2)
                # The smaller ring also exercises non-power-of-two wrap.
                if [[ $chip == rp2350 ]]; then config+=(-DPROCESS_CONF_MAILBOX_SIZE=9); fi
                for inbox in 0 1; do
                    bash tools/build_rp2.sh "$chip" "$sketch" "${config[@]}" -DPROCESS_CONF_EVENT_INBOX=$inbox
                    for skew in 1:1 1:13 13:1 1:64 64:1; do
                        echo "== $chip mailbox reuse inbox=$inbox skew=$skew =="
                        check "$chip" --core-skew "$skew"
                    done
                done
            done ;;
        # Focused reproduction for the M33 paired-store regression.
        rp2350-pipe)
            sketch=tools/tests/process_turns.ino
            bash tools/build_rp2.sh rp2350 "$sketch" -DTEST_PIPE_TURNS=1
            check rp2350 ;;
        *) echo "usage: $0 [avr] [rp2] [rp2350-pipe]" >&2; exit 2 ;;
    esac
done
