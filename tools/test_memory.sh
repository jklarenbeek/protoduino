#!/usr/bin/env bash
# Host checks by default. Pass avr and/or rp2 for simulated firmware.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
flags=(-Isrc -Isrc/sys -O2 -Wall -Wextra -Werror)
"${CC:-cc}" -std=gnu11 "${flags[@]}" -c src/sys/mem.c -o "$tmp/mem.o"
cat > "$tmp/main.cpp" <<'EOF'
#include <sys/mem.h>
#include <sys/mem.h>
#include <type_traits>
static_assert(std::is_same<decltype(free_mem()), int32_t>::value, "memory result width");
int main() { return free_mem() != FREE_MEM_UNAVAILABLE; }
EOF
"${CXX:-c++}" -std=c++11 "${flags[@]}" "$tmp/main.cpp" "$tmp/mem.o" -o "$tmp/check"
"$tmp/check"
echo "PASS C and C++ linkage, unsupported host heap"

sim="${PROTOSIM:-../protosim/bin/protosim}"
probe() {
    local chip=$1
    shift
    local elf="tools/out/memory-$chip.elf" args=() flash ram
    if [[ $chip == atmega* ]]; then
        args=(-m "$chip")
        bash tools/build_sketch.sh "$chip" 16000000 tools/tests/memory.ino "$@" > "$tmp/report"
        # Cross-check separately by section name, including the initialized
        # bytes copied to SRAM. The fixture retains EEPROM and fuse data.
        avr-size -Ad "$elf" > "$tmp/sections"
        grep -Eq '^\.eeprom +7 ' "$tmp/sections"
        grep -Eq '^\.fuse +3 ' "$tmp/sections"
        grep -Eq '^\.noinit +5 ' "$tmp/sections"
        flash=$(awk '$1 == ".text" || $1 == ".data" { n += $2 } END { print n }' "$tmp/sections")
        ram=$(awk '$1 ~ /^\.(data|bss|noinit)$/ { n += $2 } END { print n }' "$tmp/sections")
        if [[ $# == 0 ]]; then
            avr-nm "$elf" > "$tmp/symbols"
            if grep -Eq ' [BbDdTt] (__brkval|__flp|malloc)$' "$tmp/symbols"; then
                echo "free_mem pulled in the allocator" >&2
                exit 1
            fi
        fi
    else
        bash tools/build_rp2.sh "$chip" tools/tests/memory.ino "$@" > "$tmp/report"
        # Check the extents independently against the SDK linker symbols.
        # The bad-break fixture also puts one word in each scratch bank.
        arm-none-eabi-nm "$elf" > "$tmp/symbols"
        flash=$((16#$(awk '$3 == "__flash_binary_end" {print $1}' "$tmp/symbols") - 0x10000000))
        ram=$((16#$(awk '$3 == "__end__" {print $1}' "$tmp/symbols") - 0x20000000))
        if [[ ${1:-} == -DTEST_BAD_BREAK=1 ]]; then ram=$((ram + 8)); fi
    fi
    cat "$tmp/report"
    grep -Eq "flash +$flash B +RAM +$ram B$" "$tmp/report"
    "$sim" "$elf" "${args[@]}" --warp --run-ms 200 --exit-on-uart '<DONE>' \
        --uart0-out "$tmp/uart" > "$tmp/log" 2>&1 || { tail -12 "$tmp/log"; exit 1; }
    cat "$tmp/uart"
    echo
    grep -q '^PASS' "$tmp/uart"
    grep -q '<DONE>' "$tmp/uart"
}

dashboard() {
    local chip=$1 args=() sketch=examples/7-text-ui/21-process-mcurses/21-process-mcurses.ino
    local elf="tools/out/21-process-mcurses-$chip.elf" gap
    if [[ $chip == atmega328p ]]; then
        args=(-m "$chip")
        bash tools/build_sketch.sh "$chip" 16000000 "$sketch"
    else
        bash tools/build_rp2.sh "$chip" "$sketch"
    fi
    # Queue three commands during startup. The first command and the
    # decorative UTF-8 lines used to be lost before the display drained.
    "$sim" "$elf" "${args[@]}" --warp --run-ms 4000 --uart0-baud 9600 \
        --uart0-in $'sram\rclear\rhelp\r' --uart0-out "$tmp/uart" \
        --exit-on-uart 'Commands: help  clear  reset  sram' > "$tmp/log" 2>&1 || {
            tail -12 "$tmp/log"; exit 1;
        }
    local rule
    rule=$(printf '─%.0s' {1..80})
    [[ $(grep -aoF "$rule" "$tmp/uart" | wc -l) == 3 ]]
    grep -aFq 'Command: sram' "$tmp/uart"
    grep -aFq '(log cleared)' "$tmp/uart"
    gap=$(grep -aoE 'Heap gap: [0-9]+ B' "$tmp/uart" | awk '{ print $3 }')
    if [[ $chip == rp2040 ]]; then
        ((gap > 65535 && gap < 262144))
    else
        ((gap > 0 && gap < 2048))
    fi
    grep -aFq "[6;13H$gap B" "$tmp/uart"
    echo "PASS $chip dashboard and sram command, $gap B"
}

for arch in "$@"; do
    case "$arch" in
        avr)
            for chip in atmega328p atmega2560; do
                probe "$chip"
                probe "$chip" -DTEST_ALLOCATOR=1
            done
            dashboard atmega328p ;;
        rp2)
            for chip in rp2040 rp2350; do
                probe "$chip"
                probe "$chip" -DTEST_BAD_BREAK=1
            done
            dashboard rp2040 ;;
        *) echo "usage: $0 [avr] [rp2]" >&2; exit 2 ;;
    esac
done
