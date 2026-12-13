#!/usr/bin/env bash
# Message ring, scheduler, shell and on-device timings under Protosim.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"

host() {
    local flags=(-O2 -Isrc -Isrc/sys -Wall -Wextra -Werror -Wno-comment -Wno-implicit-fallthrough)
    local inbox pipes channels readonly routes
    "${CC:-cc}" -std=gnu11 "${flags[@]}" tools/tests/ipc_ring.c -o "$tmp/ring"
    "$tmp/ring"
    "${CXX:-c++}" -std=gnu++11 -x c++ "${flags[@]}" tools/tests/ipc_ring.c -o "$tmp/ring_cpp"
    "$tmp/ring_cpp"
    echo "PASS message ring C11 and C++11"
    local invalid
    for invalid in IPC_CONF_SUBSCRIBERS=0 IPC_CONF_SUBSCRIBERS=9 IPC_CONF_CHANNELS=256 IPC_CONF_ROUTES=256; do
        if "${CC:-cc}" -std=gnu11 "${flags[@]}" -D"$invalid" -fsyntax-only \
            src/sys/ipc_messages.c > "$tmp/error" 2>&1; then
            echo "unexpectedly accepted $invalid" >&2
            exit 1
        fi
        grep -q "${invalid%=*}" "$tmp/error" || { cat "$tmp/error"; exit 1; }
    done
    echo "PASS message configuration bounds"
    for channels in 0 1; do
        for routes in 0 2; do
            for readonly in 0 1; do
                "${CC:-cc}" -std=gnu11 "${flags[@]}" -DIPC_CONF_CHANNELS="$channels" \
                    -DIPC_CONF_ROUTES="$routes" -DSHELL_CONF_READONLY="$readonly" \
                    tools/tests/ipc_shell.c src/sys/{process,ipc,ipc_messages}.c -o "$tmp/shell"
                "$tmp/shell"
                echo "PASS message shell channels=$channels routes=$routes readonly=$readonly"
            done
        done
    done
    for inbox in 0 1; do
        for pipes in 0 1; do
            "${CC:-cc}" -std=gnu11 "${flags[@]}" -DIPC_CONF_CHANNELS=2 -DIPC_CONF_SUBSCRIBERS=2 \
                -DPROCESS_CONF_EVENT_INBOX="$inbox" -DPROCESS_CONF_PIPELINES="$pipes" \
                tools/tests/ipc_messages.c src/sys/{process,ipc,ipc_messages}.c -o "$tmp/messages"
            "$tmp/messages"
            echo "PASS message channels inbox=$inbox pipelines=$pipes"
        done
        for channels in 0 1; do
            "${CC:-cc}" -std=gnu11 "${flags[@]}" -DIPC_CONF_ROUTES=3 -DIPC_CONF_CHANNELS="$channels" \
                -DPROCESS_CONF_PIPELINES=0 -DPROCESS_CONF_EVENT_QUEUE_SIZE=3 \
                -DPROCESS_CONF_EVENT_INBOX="$inbox" -DPROCESS_CONF_INBOX_SIZE=2 \
                tools/tests/ipc_routes.c src/sys/{process,ipc,ipc_messages}.c -o "$tmp/routes"
            "$tmp/routes"
            echo "PASS direct posts channels=$channels inbox=$inbox"
        done
    done
}

tiny() {
    local chip=$1 end
    local elf="tools/out/54-notify-$chip.elf"
    bash tools/build_sketch.sh "$chip" 8000000 examples/6-attiny/54-notify/54-notify.ino \
        -DIPC_CONF_ROUTES=2 -DIPC_MSG_MAX_ARGS=1 -DPROCESS_CONF_NO_PROCESS_NAMES=1 \
        -DPROCESS_CONF_PIPELINES=0
    end=$(avr-nm "$elf" | awk '$3 == "__heap_start" {print $1}')
    # SPL is at data address 0x5d on the 25/45/85. Observe each instruction.
    "$sim" "$elf" -m "$chip" -f 8000000 --warp --run-ms 6 -t 1 -w 93:2:sp \
        --pin-log B0 --pin-log B1 --pin-log B2 --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
        { tail -12 "$tmp/log"; exit 1; }
    grep '^\[PIN\]' "$tmp/log"
    awk -v end=$((0x$end - 0x800000)) '
         $1 == "sp" {
             gsub(/[()]/, "", $NF)
             if (!n++) low = high = $NF + 0
             if ($NF + 0 < low) low = $NF + 0
         }
         $1 == "[PIN]" && $2 == "B0=1" { ++a }
         $1 == "[PIN]" && $2 == "B1=1" { ++b }
         $1 == "[PIN]" && $2 == "B2=1" { ++bad }
         END {
             print "stack B", high - low, "spare B", low + 1 - end
             exit !(n && high > low && low + 1 >= end && a == 1 && b == 1 && !bad)
         }' "$tmp/log"
    echo "PASS two direct notifications $chip"
}

board() {
    local chip=$1 mode
    local build args=()
    if [[ $chip == atmega* ]]; then
        build=(bash tools/build_sketch.sh "$chip" 16000000)
        args=(-m "$chip" -f 16000000)
    else
        build=(bash tools/build_rp2.sh "$chip")
    fi
    for mode in off shared direct; do
        echo "== $chip $mode =="
        local flags=()
        if [[ $mode == shared ]]; then flags=(-DIPC_CONF_CHANNELS=1 -DIPC_CONF_SUBSCRIBERS=2); fi
        if [[ $mode == direct ]]; then flags=(-DIPC_CONF_ROUTES=2); fi
        "${build[@]}" tools/tests/ipc_bench.ino "${flags[@]}"
        "$sim" "tools/out/ipc_bench-$chip.elf" "${args[@]}" --warp --run-ms 250 \
            --exit-on-uart '<DONE>' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
            { tail -12 "$tmp/log"; cat "$tmp/uart"; exit 1; }
        cat "$tmp/uart"
        echo
        grep -q '^PASS' "$tmp/uart"
        grep -q '<DONE>' "$tmp/uart"
    done
    "${build[@]}" examples/5-systems/45-messages/45-messages.ino \
        -DIPC_CONF_CHANNELS=1 -DIPC_CONF_SUBSCRIBERS=2
    "$sim" "tools/out/45-messages-$chip.elf" "${args[@]}" --warp --run-ms 2500 \
        --uart0-baud 1200 --uart0-in $'join screen serial:0\rjoin log serial:0\rsub temp screen latest\rsub temp log all\ripc\rwrite temp x\rstop log\rwrite temp xyz\rcont log\runsub temp screen\rwrite temp k\ripc\rkill log\ripc\r' \
        --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 || { tail -12 "$tmp/log"; exit 1; }
    # The paused log reader catches up. Removing screen leaves its pipe alone.
    # Killing log removes the last subscription.
    tr -d '\r' < "$tmp/uart" > "$tmp/lines"
    [[ $(grep -c 'S21°C' "$tmp/lines") == 4 && $(grep -c 'L21°C' "$tmp/lines") == 5 &&
       $(grep -cx 'temp => screen latest' "$tmp/lines") == 1 &&
       $(grep -cx 'temp => log all' "$tmp/lines") == 2 &&
       $(grep -cx 'screen > serial:0' "$tmp/lines") == 3 ]] || { cat "$tmp/lines"; exit 1; }
    echo "PASS message shell $chip"
}

cores() {
    local chip=$1 skew
    bash tools/build_rp2.sh "$chip" tools/tests/ipc_cores.ino -DIPC_CONF_CHANNELS=1 \
        -DIPC_CONF_SUBSCRIBERS=2 -DIPC_CONF_ROUTES=1 -DPROCESS_CONF_CORES=2 -DPROCESS_CONF_MAILBOX_SIZE=2
    for skew in 1:1 1:13 13:1 1:64 64:1; do
        "$sim" "tools/out/ipc_cores-$chip.elf" --warp --run-ms 500 --core-skew "$skew" \
            --exit-on-uart '<DONE>' --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 ||
            { tail -12 "$tmp/log"; cat "$tmp/uart"; exit 1; }
        grep -q '^PASS' "$tmp/uart" || { tail -12 "$tmp/log"; cat "$tmp/uart"; exit 1; }
        echo "PASS message channels $chip skew=$skew"
    done
}

for target in "${@:-host}"; do
    case "$target" in
        host) host ;;
        avr) tiny attiny25; tiny attiny45; tiny attiny85; board atmega328p; board atmega2560 ;;
        rp2) board rp2040; board rp2350; cores rp2040; cores rp2350 ;;
        *) echo "usage: $0 [host] [avr] [rp2]" >&2; exit 2 ;;
    esac
done
