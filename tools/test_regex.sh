#!/usr/bin/env bash
# Host tests always run. Add avr and/or rp2 for simulator and cross builds.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
cc="${CC:-cc}"
flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -Isrc -Isrc/sys
       -Iexamples/7-text-ui/27-regex -Iexamples/7-text-ui/28-regex-backtrack -DREGEX_CONF_ENABLED=1)
engine=(src/lib/text/regex/{program,compile,execute,backtrack}.c)
text=(src/lib/text/{utf8,rune16,rune32}.c)
rich=(-DREGEX_CONF_COMPILE=1 -DREGEX_CONF_CAPTURES=4 -DREGEX_CONF_IGNORECASE=1 -DREGEX_CONF_NAMED=1)
sketch=examples/7-text-ui/27-regex
backtrack=examples/7-text-ui/28-regex-backtrack
filter=examples/4-modules/34-regex
sim="${PROTOSIM:-../protosim/bin/protosim}"

tools/regexc temperature '^T=-?[0-9]+°C$' > "$tmp/temperature.h"
cmp "$tmp/temperature.h" "$sketch/temperature.h"
cmp "$tmp/temperature.h" "$filter/temperature.h"
tools/regexc --capture repeated '^([^:]+):\1$' > "$tmp/repeated.h"
cmp "$tmp/repeated.h" "$backtrack/repeated.h"
if tools/regexc --capture bad '(a)\2' > "$tmp/bad.h" 2>"$tmp/error"; then exit 1; fi
grep -q 'syntax error at byte 3' "$tmp/error"
if tools/regexc bad '(a' > "$tmp/bad.h" 2>"$tmp/error"; then exit 1; fi
grep -q 'syntax error at byte 2' "$tmp/error"

host() {
    "$cc" "${flags[@]}" -Wno-parentheses "$@" tools/tests/regex.c "${engine[@]}" "${text[@]}" -o "$tmp/re"
    "$tmp/re"
}
host
host -DREGEX_CONF_SPANS=1 -DREGEX_CONF_CLASSES=0
host -DREGEX_CONF_ALTERNATION=0 -DREGEX_CONF_SEARCH=0
host -DREGEX_CONF_CLASSES=0 -DREGEX_CONF_REPEAT=0 -DREGEX_CONF_ALTERNATION=0 \
     -DREGEX_CONF_SEARCH=0 -DREGEX_CONF_STREAM=0 -DPROCESS_CONF_PIPELINES=0
host "${rich[@]}" -DREGEX_CONF_MAX_STATES=255
host "${rich[@]}" -DPROTODUINO_UNICODE_LEVEL=0 -funsigned-char
host -DREGEX_CONF_BACKTRACK=1
host -DREGEX_CONF_BACKTRACK=1 -DREGEX_CONF_CAPTURES=10 -DREGEX_CONF_STREAM=0
host -DREGEX_CONF_BACKTRACK=1 "${rich[@]}" -DREGEX_CONF_MAX_STATES=255
host -DREGEX_CONF_BACKTRACK=1 -DREGEX_CONF_BACKREF=0 -DREGEX_CONF_REPEAT=0
host -DREGEX_CONF_BACKTRACK=1 -DREGEX_CONF_CAPTURES=0 -DREGEX_CONF_STREAM=0 \
     -DREGEX_CONF_SEARCH=0 -DREGEX_CONF_CLASSES=0 -DREGEX_CONF_REPEAT=0 \
     -DREGEX_CONF_ALTERNATION=0 -DPROCESS_CONF_PIPELINES=0
"$cc" "${flags[@]}" -DREGEX_CONF_BACKTRACK=1 -DREGEX_CONF_BACKTRACK_BYTES=8 \
    -DREGEX_CONF_BACKTRACK_FRAMES=2 -DREGEX_CONF_BACKTRACK_STEPS=20 \
    tools/tests/regex_limits.c "${engine[@]}" -o "$tmp/limits"
"$tmp/limits"
for bt in 0 1; do
  for forward in 0 1; do
    for inbox in 0 1; do
        "$cc" "${flags[@]}" -Wno-comment -Wno-implicit-fallthrough \
            -DREGEX_CONF_BACKTRACK=$bt -DREGEX_CONF_BACKTRACK_BYTES=16 -DREGEX_CONF_COMPILE=0 \
            -DREGEX_PIPE_CONF_BUDGET=1 -DREGEX_PIPE_CONF_SIZE=4 \
            -DREGEX_PIPE_CONF_FORWARD=$forward -DPROCESS_CONF_EVENT_INBOX=$inbox \
            -DIPC_CONF_FAST_BYTE=$inbox tools/tests/regex_pipe.c "${engine[@]}" \
            src/sys/{ipc,process}.c -o "$tmp/pipe"
        "$tmp/pipe"
    done
  done
done

target() {
    local chip=$1 dir=$2 name=${2##*/} run=1
    shift 2
    local elf="tools/out/$name-$chip.elf"
    local args=(--warp --uart0-out "$tmp/uart" --run-ms 450)
    case "$chip" in
        atmega*)
            bash tools/build_sketch.sh "$chip" 16000000 "$dir/$name.ino" -DREGEX_CONF_ENABLED=1 "$@"
            args+=(-m "$chip")
            if [[ "$name" == 2[78]-regex* && "$chip" == atmega328p ]]; then
                avr-nm "$elf" > "$tmp/nm"
                if grep -Eq 'regex_compile|rune16_|__tolower|__alpha|malloc' "$tmp/nm"; then
                    echo "unexpected dependency in the flash-only build" >&2
                    exit 1
                fi
            fi ;;
        rp*)
            bash tools/build_rp2.sh "$chip" "$dir/$name.ino" -DREGEX_CONF_ENABLED=1 "$@"
            if [[ "$chip" == rp2350 ]]; then run=0; fi ;;
    esac
    if (( ! run )); then return; fi
    if [[ "$name" == 27-regex ]]; then
        args+=(--exit-on-uart '<DONE>')
        printf 'PASS regex\n<DONE>' > "$tmp/want"
    elif [[ "$name" == 28-regex-backtrack ]]; then
        args+=(--exit-on-uart '<DONE>')
        printf 'PASS backtrack\n<DONE>' > "$tmp/want"
    else
        args+=(--uart0-in $'T=-42°C\nT=bad\nT=0°C\n')
        if [[ " $* " == *" -DREGEX_PIPE_CONF_FORWARD=1 "* ]]; then
            printf 'T=-42°C\nT=0°C\n' > "$tmp/want"
        else
            printf '101' > "$tmp/want"
        fi
    fi
    "$sim" "$elf" "${args[@]}" > "$tmp/sim.log" 2>&1 || { tail "$tmp/sim.log"; exit 1; }
    cmp "$tmp/want" "$tmp/uart"
    echo "PASS $name on $chip $*"
}

far_flash() {
    # Force the program above the near address range. Protosim loads
    # this separate flash section from the ELF.
    cp "$sketch/27-regex.ino" "$tmp/27-regex-far.ino"
    sed 's/CC_PROGMEM/__attribute__((section(".rxhigh"), used))/' \
        "$sketch/temperature.h" > "$tmp/temperature.h"
    bash tools/build_sketch.sh atmega2560 16000000 "$tmp/27-regex-far.ino" -DREGEX_CONF_ENABLED=1
    avr-gcc -Os -mmcu=atmega2560 -flto -fuse-linker-plugin \
        -Wl,--gc-sections,--section-start=.rxhigh=0x11000 \
        -o "$tmp/far.elf" tools/out/27-regex-far-atmega2560-*.o
    avr-objdump -h "$tmp/far.elf" > "$tmp/sections"
    grep -Eq '\.rxhigh +[0-9a-f]+ +00011000 ' "$tmp/sections"
    "$sim" "$tmp/far.elf" -m atmega2560 --warp --run-ms 450 --uart0-out "$tmp/uart" \
        --exit-on-uart '<DONE>' > "$tmp/sim.log" 2>&1 || { tail "$tmp/sim.log"; exit 1; }
    printf 'PASS regex\n<DONE>' | cmp - "$tmp/uart"
    echo "PASS ATmega2560 far flash"
}

for suite in "$@"; do
    case "$suite" in
        avr)
            target atmega328p "$sketch"
            target atmega2560 "$sketch" "${rich[@]}"
            target atmega328p "$backtrack" -DREGEX_CONF_BACKTRACK=1 -DREGEX_CONF_STREAM=0 \
                -DREGEX_CONF_BACKTRACK_FRAMES=4
            target atmega328p "$backtrack" -DREGEX_CONF_BACKTRACK=1
            target atmega2560 "$backtrack" -DREGEX_CONF_BACKTRACK=1 -DREGEX_CONF_COMPILE=1
            far_flash
            for chip in atmega328p atmega2560; do
                target "$chip" "$filter" -DIPC_CONF_FAST_BYTE=1
            done
            target atmega328p "$filter" -DIPC_CONF_FAST_BYTE=1 -DREGEX_CONF_BACKTRACK=1 \
                -DREGEX_PIPE_CONF_FORWARD=1 -DREGEX_PIPE_CONF_BUDGET=16 ;;
        rp2)
            for chip in rp2040 rp2350; do
                target "$chip" "$sketch" "${rich[@]}"
                target "$chip" "$backtrack" -DREGEX_CONF_BACKTRACK=1
                target "$chip" "$filter" -DIPC_CONF_FAST_BYTE=1 -DPROCESS_CONF_CORES=2
            done
            target rp2040 "$filter" -DIPC_CONF_FAST_BYTE=1 -DPROCESS_CONF_CORES=2 \
                -DREGEX_CONF_BACKTRACK=1 -DREGEX_PIPE_CONF_FORWARD=1 -DREGEX_PIPE_CONF_BUDGET=16 ;;
        *) echo "usage: tools/test_regex.sh [avr] [rp2]" >&2; exit 2 ;;
    esac
done
