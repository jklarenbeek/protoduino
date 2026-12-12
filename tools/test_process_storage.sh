#!/usr/bin/env bash
# Host plus optional AVR positive and negative compilation checks.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
flags=(-std=gnu11 -Isrc -Isrc/sys -O2 -Wall -Wextra -Werror -Wno-comment -Wno-implicit-fallthrough)
for names in yes no; do
    opts=()
    if [[ "$names" = no ]]; then opts+=(-DPROCESS_CONF_NO_PROCESS_NAMES=1); fi
    for inbox in 0 1; do
        "${CC:-cc}" "${flags[@]}" "${opts[@]}" -DPROCESS_CONF_EVENT_INBOX=$inbox \
            -DIPC_CONF_FAST_BYTE=$inbox tools/tests/process_storage.c src/sys/{process,ipc}.c -o "$tmp/test"
        "$tmp/test"
    done
    if [[ "${1:-}" = avr ]]; then
        avr-gcc "${flags[@]}" "${opts[@]}" -mmcu=atmega328p -DF_CPU=16000000UL \
            -c tools/tests/process_storage.c -o "$tmp/ok.o"
        for macro in PROCESS_DEFINE DEVICE_DEFINE; do
            if avr-gcc -std=gnu11 -mmcu=atmega328p -DF_CPU=16000000UL -Isrc -Isrc/sys \
                "${opts[@]}" -x c -c -o "$tmp/bad.o" - 2>"$tmp/error" <<EOF
#include <sys/process.h>
$macro(too_large, "oversize", 1, uint8_t buf[256 - sizeof(struct process)];);
EOF
            then
                echo "oversized $macro unexpectedly compiled" >&2
                exit 1
            fi
            grep -q 'exceeds process descriptor size' "$tmp/error"
        done
        echo "PASS AVR 255-byte limit (names $names)"
    fi
done
