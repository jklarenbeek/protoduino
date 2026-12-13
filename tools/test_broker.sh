#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"
flags=(-DIPC_CONF_CHANNELS=3 -DIPC_CONF_SUBSCRIBERS=3 -DIPC_CONF_BROKER=1)

host() {
    local budget inbox
    for budget in 1 2 8; do
        for inbox in 0 1; do
            "${CC:-cc}" -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-comment -Wno-implicit-fallthrough \
                -Isrc -Isrc/sys "${flags[@]}" -DIPC_CONF_ROUTES=$inbox -DPROCESS_CONF_EVENT_INBOX=$inbox \
                -DIPC_CONF_BROKER_BUDGET=$budget tools/tests/broker.c src/sys/{process,ipc,ipc_messages}.c \
                -o "$tmp/host"
            "$tmp/host"
            echo "PASS broker budget=$budget inbox=$inbox"
        done
    done
}
board() {
    local chip=$1 build args=() mode defs
    if [[ $chip == atmega* ]]; then
        build=(bash tools/build_sketch.sh "$chip" 16000000)
        args=(-m "$chip" -f 16000000)
    else
        build=(bash tools/build_rp2.sh "$chip")
    fi
    for mode in 0 1 2; do
        defs=()
        if ((mode)); then defs=("${flags[@]}" -DIPC_CONF_BROKER_BUDGET="$mode"); fi
        echo "== $chip broker budget=$mode =="
        "${build[@]}" examples/5-systems/49-topics/49-topics.ino "${defs[@]}"
        "$sim" "tools/out/49-topics-$chip.elf" "${args[@]}" --warp --run-ms 200 \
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
