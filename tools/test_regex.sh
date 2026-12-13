#!/usr/bin/env bash
# Host tests always run. Add avr and/or rp2 for simulator and cross builds.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
cc="${CC:-cc}"
flags=(-std=gnu11 -O2 -Wall -Wextra -Werror -Isrc -Isrc/sys
       -Iexamples/7-text-ui/27-regex -Iexamples/7-text-ui/28-regex-backtrack
       -Iexamples/4-modules/34-regex -DREGEX_CONF_ENABLED=1)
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

tools/regexc --dfa temperature '^T=-?[0-9]+°C$' > "$tmp/temperature_dfa.h"
cmp "$tmp/temperature_dfa.h" "$filter/temperature_dfa.h"
reject_dfa() {
    local reason=$1
    shift
    if tools/regexc --dfa "$@" > "$tmp/bad.h" 2>"$tmp/error"; then exit 1; fi
    test ! -s "$tmp/bad.h"
    grep -q "$reason" "$tmp/error"
}
reject_dfa 'state limit' --max-states 7 temp '^T=-?[0-9]+°C$'
reject_dfa 'byte limit' --max-bytes 112 temp '^T=-?[0-9]+°C$'
reject_dfa 'state limit' many '(a|b)*a(a|b)(a|b)(a|b)(a|b)(a|b)(a|b)(a|b)(a|b)'
reject_dfa 'named classes' bad '\w+'
reject_dfa 'unsupported' bad '(a)\1'
reject_dfa 'usage' --capture bad '(a)'
reject_dfa 'limits' --max-states 256 bad a
reject_dfa 'limits' --max-bytes -1 bad a

"$cc" "${flags[@]}" -DREGEX_CONF_MAX_STATES=255 tools/tests/regex_dfa.c \
    tools/regex_dfa.c "${engine[@]}" -o "$tmp/oracle"
"$cc" "${flags[@]}" -DREGEX_CONF_MAX_STATES=255 -DREGEX_CONF_DFA=1 \
    tools/tests/regex_dfa.c "${engine[@]}" -o "$tmp/dfa"
"$tmp/oracle" "$tmp/tables" > "$tmp/nfa.out"
"$tmp/dfa" "$tmp/tables" > "$tmp/dfa.out"
cmp "$tmp/nfa.out" "$tmp/dfa.out"
echo "PASS DFA statuses and consumed prefixes at every split"
for states in 7 8; do
    # Version 2 has no parser, thread lists or feature-specific opcodes.
    "$cc" "${flags[@]}" -DREGEX_CONF_DFA=1 -DREGEX_CONF_DFA_SPARSE=0 \
        -DREGEX_CONF_MAX_STATES=$states -DREGEX_CONF_STREAM=0 -DPROCESS_CONF_PIPELINES=0 \
        -DREGEX_CONF_CLASSES=0 -DREGEX_CONF_ALTERNATION=0 -DREGEX_CONF_REPEAT=0 \
        tools/tests/regex_dfa_direct.c src/lib/text/regex/{program,execute}.c -o "$tmp/direct"
    "$tmp/direct"
done
for option in BACKTRACK COMPILE SEARCH IGNORECASE NAMED CAPTURES SPANS BACKREF; do
    if "$cc" "${flags[@]}" -DREGEX_CONF_DFA=1 "-DREGEX_CONF_$option=1" -fsyntax-only \
        tools/tests/regex_dfa_direct.c 2> "$tmp/error"; then exit 1; fi
    grep -q 'regex: DFA requires' "$tmp/error"
done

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
for driver in nfa backtrack dfa; do
  opts=()
  case "$driver" in
    backtrack) opts=(-DREGEX_CONF_BACKTRACK=1 -DREGEX_CONF_BACKTRACK_BYTES=16) ;;
    dfa) opts=(-DREGEX_CONF_DFA=1) ;;
  esac
  for forward in 0 1; do
    for inbox in 0 1; do
      for framing in lf crlf; do
        record=(-DREGEX_PIPE_CONF_SIZE=4)
        if [[ $framing == crlf ]]; then
            record=(-DREGEX_PIPE_CONF_SIZE=2 -DREGEX_PIPE_CONF_CRLF=1 -DREGEX_PIPE_CONF_MAX_BYTES=9)
        fi
        "$cc" "${flags[@]}" -Wno-comment -Wno-implicit-fallthrough \
            "${opts[@]}" -DREGEX_CONF_COMPILE=0 \
            -DREGEX_PIPE_CONF_BUDGET=1 "${record[@]}" \
            -DREGEX_PIPE_CONF_FORWARD=$forward -DPROCESS_CONF_EVENT_INBOX=$inbox \
            -DIPC_CONF_FAST_BYTE=$inbox tools/tests/regex_pipe.c "${engine[@]}" \
            src/sys/{ipc,process}.c -o "$tmp/pipe"
        "$tmp/pipe"
      done
    done
  done
done

target() {
    local chip=$1 dir=$2 name=${2##*/} run=1 duration=450
    shift 2
    local elf="tools/out/$name-$chip.elf"
    local args=(--warp --uart0-out "$tmp/uart")
    case "$chip" in
        atmega*)
            bash tools/build_sketch.sh "$chip" 16000000 "$dir/$name.ino" -DREGEX_CONF_ENABLED=1 "$@"
            args+=(-m "$chip")
            if [[ "$chip" == atmega328p && ( "$name" == 2[78]-regex* || " $* " == *" -DREGEX_CONF_DFA=1 "* ) ]]; then
                avr-nm "$elf" > "$tmp/nm"
                if grep -Eq 'regex_compile|rune16_|__tolower|__alpha|malloc' "$tmp/nm"; then
                    echo "unexpected dependency in the flash-only build" >&2
                    exit 1
                fi
            fi ;;
        rp*)
            bash tools/build_rp2.sh "$chip" "$dir/$name.ino" -DREGEX_CONF_ENABLED=1 "$@"
            if [[ "$chip" == rp2350 && "$name" != 27-regex-dfa && " $* " != *" -DREGEX_PIPE_CONF_CRLF=1 "* ]]; then run=0; fi ;;
    esac
    if (( ! run )); then return; fi
    if [[ "$name" == 27-regex* ]]; then
        args+=(--exit-on-uart '<DONE>')
        printf 'PASS regex\n<DONE>' > "$tmp/want"
    elif [[ "$name" == 28-regex-backtrack ]]; then
        args+=(--exit-on-uart '<DONE>')
        printf 'PASS backtrack\n<DONE>' > "$tmp/want"
    elif [[ " $* " == *" -DREGEX_PIPE_CONF_FORWARD=1 "* ]]; then
        args+=(--uart0-in $'T=-42°C\nT=bad\nT=0°C\n')
        printf 'T=-42°C\nT=0°C\n' > "$tmp/want"
    elif [[ " $* " == *" -DREGEX_PIPE_CONF_CRLF=1 "* ]]; then
        printf 'T=-42°C\r\nT=0°C\nT=11°C\r\nT=8°C\nT=123456789012°C\r\nT=5°C\r\n' > "$tmp/input"
        printf '1111!1' > "$tmp/want"
        args+=(--uart0-in-file "$tmp/input" --uart0-baud 115200)
        duration=175
    else
        # A poll lost to an ISR during dispatch stalls the reader until
        # the next tick. A 64-byte RX ring cannot hold that much traffic.
        for ((i=0; i<1000; ++i)); do printf 'T=-42°C\nT=bad\nT=0°C\n'; done > "$tmp/input"
        for ((i=0; i<1000; ++i)); do printf '101'; done > "$tmp/want"
        args+=(--uart0-in-file "$tmp/input" --uart0-baud 115200)
        duration=2300
    fi
    "$sim" "$elf" "${args[@]}" --run-ms "$duration" > "$tmp/sim.log" 2>&1 || { tail "$tmp/sim.log"; exit 1; }
    cmp "$tmp/want" "$tmp/uart"
    echo "PASS $name on $chip $*"
}

# Use the existing flash matcher with a generated table and no process
# pipelines. Both builders still compile the serial adapter sources.
standalone() {
    local dir="$tmp/27-regex-dfa"
    mkdir -p "$dir"
    cp "$sketch/27-regex.ino" "$dir/27-regex-dfa.ino"
    cp "$filter/temperature_dfa.h" "$dir/temperature.h"
    target "$1" "$dir" -DREGEX_CONF_DFA=1 -DREGEX_CONF_DFA_SPARSE=0 \
        -DREGEX_CONF_STREAM=0 -DPROCESS_CONF_PIPELINES=0
}

far_flash() {
    # Force the program above the near address range. Protosim loads
    # this separate flash section from the ELF.
    cp "$sketch/27-regex.ino" "$tmp/27-regex-far.ino"
    sed 's/CC_PROGMEM/__attribute__((section(".rxhigh"), used))/' \
        "$1" > "$tmp/temperature.h"
    shift
    bash tools/build_sketch.sh atmega2560 16000000 "$tmp/27-regex-far.ino" -DREGEX_CONF_ENABLED=1 "$@"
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
            far_flash "$sketch/temperature.h"
            far_flash "$filter/temperature_dfa.h" -DREGEX_CONF_DFA=1
            for chip in atmega328p atmega2560; do
                standalone "$chip"
                target "$chip" "$filter" -DIPC_CONF_FAST_BYTE=1 -DREGEX_PIPE_CONF_CRLF=1 -DREGEX_PIPE_CONF_MAX_BYTES=16
                target "$chip" "$filter" -DIPC_CONF_FAST_BYTE=1
                target "$chip" "$filter" -DIPC_CONF_FAST_BYTE=1 -DREGEX_CONF_DFA=1 \
                    -DREGEX_CONF_DFA_SPARSE=0 -DREGEX_PIPE_CONF_BUDGET=16
            done
            target atmega328p "$filter" -DIPC_CONF_FAST_BYTE=1 -DREGEX_CONF_BACKTRACK=1 \
                -DREGEX_PIPE_CONF_FORWARD=1 -DREGEX_PIPE_CONF_BUDGET=16 ;;
        rp2)
            for chip in rp2040 rp2350; do
                standalone "$chip"
                target "$chip" "$filter" -DIPC_CONF_FAST_BYTE=1 -DREGEX_PIPE_CONF_CRLF=1 -DREGEX_PIPE_CONF_MAX_BYTES=16
                target "$chip" "$sketch" "${rich[@]}"
                target "$chip" "$backtrack" -DREGEX_CONF_BACKTRACK=1
                target "$chip" "$filter" -DIPC_CONF_FAST_BYTE=1 -DPROCESS_CONF_CORES=2
                target "$chip" "$filter" -DIPC_CONF_FAST_BYTE=1 -DPROCESS_CONF_CORES=2 \
                    -DREGEX_CONF_DFA=1 -DREGEX_CONF_DFA_SPARSE=0 -DREGEX_PIPE_CONF_BUDGET=16
            done
            target rp2040 "$filter" -DIPC_CONF_FAST_BYTE=1 -DPROCESS_CONF_CORES=2 \
                -DREGEX_CONF_DFA=1 -DREGEX_PIPE_CONF_FORWARD=1 -DREGEX_PIPE_CONF_BUDGET=16
            target rp2040 "$filter" -DIPC_CONF_FAST_BYTE=1 -DPROCESS_CONF_CORES=2 \
                -DREGEX_CONF_BACKTRACK=1 -DREGEX_PIPE_CONF_FORWARD=1 -DREGEX_PIPE_CONF_BUDGET=16 ;;
        *) echo "usage: tools/test_regex.sh [avr] [rp2]" >&2; exit 2 ;;
    esac
done
