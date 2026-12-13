#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"
flags=(-std=gnu11 -Isrc -Isrc/sys -O2 -Wall -Wextra -Werror -Wno-comment -Wno-implicit-fallthrough)

host() {
    local names args
    for names in 0 1; do
        for args in 0 1; do
            "${CC:-cc}" "${flags[@]}" -DSHELL_CONF_ARGS=$args -DSHELL_CONF_NAMES=$names \
                -DPROCESS_CONF_EVENT_INBOX=$args tools/tests/shell.c src/sys/{process,ipc}.c -o "$tmp/cli"
            "$tmp/cli"
            echo "PASS launch names=$names args=$args"
        done
    done
    for readonly_build in 0 1; do
        "${CC:-cc}" "${flags[@]}" -DSHELL_CONF_READONLY=$readonly_build \
            tools/tests/shell_lab.c src/sys/{process,ipc}.c -o "$tmp/lab"
        "$tmp/lab"
        echo "PASS shell lab readonly=$readonly_build"
    done
}

board() {
    local chip=$1 build args=()
    if [[ $chip == atmega* ]]; then
        build=(bash tools/build_sketch.sh "$chip" 16000000)
        args=(-m "$chip" -f 16000000)
    else
        build=(bash tools/build_rp2.sh "$chip")
    fi
    local demo=examples/5-systems/40-shell/40-shell.ino
    "${build[@]}" "$demo" -DSHELL_CONF_ARGS=0 -DSHELL_CONF_NAMES=0
    "${build[@]}" "$demo"
    "$sim" "tools/out/40-shell-$chip.elf" "${args[@]}" --warp --run-ms 630 \
        --uart0-in $'run 20\rrun 2xyz\rrun upper\rjoin upper serial:0\rwrite upper abcdefghi\rwrite upper abcdef°\rwrite upper ok\rkill ticker\rrun ticker 100\rjoin ticker serial:0\r' \
        --uart0-baud 9600 --uart0-out "$tmp/out" > "$tmp/log" 2>&1 || { tail "$tmp/log"; exit 1; }
    tr -d '\r' < "$tmp/out" > "$tmp/lines"
    [[ $(grep -cx '?' "$tmp/lines") == 4 && $(grep -cx 'ok' "$tmp/lines") == 6 ]] &&
        grep -q '^> OKkill ticker' "$tmp/lines" && grep -q '^> 1234$' "$tmp/lines" ||
        { cat "$tmp/out"; exit 1; }
    echo "PASS shell launch and byte delivery $chip"
    demo=examples/5-systems/46-shell-lab/46-shell-lab.ino
    "${build[@]}" "$demo"
    "$sim" "tools/out/46-shell-lab-$chip.elf" "${args[@]}" --warp --run-ms 660 \
        --uart0-in $'help ticker\rrun ticker slow 1000\rticker fast 100 | upper | serial:0\rshow fast\rset fast 250\rshow fast\rps\ripc\r' \
        --uart0-baud 9600 --uart0-out "$tmp/lab-out" > "$tmp/log" 2>&1 || { tail "$tmp/log"; exit 1; }
    tr -d '\r' < "$tmp/lab-out" > "$tmp/lines"
    for line in 'ticker [@name] [ms 1..65535]' 100 250 'slow     W 3' 'fast     W 3' \
                'fast > upper' 'upper > serial:0' '> 12'; do
        grep -Fxq "$line" "$tmp/lines" || { cat "$tmp/lines"; exit 1; }
    done
    echo "PASS named pipeline, settings and help $chip"
}

for target in "${@:-host}"; do
    case "$target" in
        host) host ;;
        avr) board atmega328p; board atmega2560 ;;
        rp2) board rp2040; board rp2350 ;;
        *) echo "usage: $0 [host] [avr] [rp2]" >&2; exit 2 ;;
    esac
done
