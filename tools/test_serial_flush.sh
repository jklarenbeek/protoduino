#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"
python3 -c 'import sys; sys.stdout.buffer.write(bytes(range(256)) * 4 + b"<DONE>")' > "$tmp/expected"
for fast in 0 1; do
    bash tools/build_sketch.sh atmega328p 16000000 tools/tests/serial_flush.ino "-DIPC_CONF_FAST_BYTE=$fast"
    "$sim" tools/out/serial_flush-atmega328p.elf -m atmega328p --warp --run-ms 2000 \
        --exit-on-uart '<DONE>' --uart0-out "$tmp/out" > "$tmp/log" 2>&1 || { tail "$tmp/log"; exit 1; }
    cmp "$tmp/expected" "$tmp/out"
    echo "PASS interrupts on and off, IPC_CONF_FAST_BYTE=$fast"
done
