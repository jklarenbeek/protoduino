#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp="$(mktemp -d)"
trap 'rm -rf -- "$tmp"' EXIT
sim="${PROTOSIM:-../protosim/bin/protosim}"
for chip in "${@:-atmega328p}"; do
    args=()
    if [[ $chip == atmega* ]]; then
        build=(bash tools/build_sketch.sh "$chip" 16000000)
        args=(-m "$chip" -f 16000000)
    else
        build=(bash tools/build_rp2.sh "$chip")
    fi
    for mode in 0000 1000 1100 1110 1101 1102; do
        echo "== $chip canvas mouse table width $mode =="
        glyph=4
        if [[ $mode != *0 ]]; then glyph=12; fi
        "${build[@]}" examples/7-text-ui/29-tui-canvas/29-tui-canvas.ino \
            -DTUI_RENDER_MODE=TUI_RENDER_BUFFERED -DTUI_MAX_ELEMENTS=4 \
            -DTUI_CONF_CANVAS="${mode:0:1}" -DTUI_CONF_MOUSE="${mode:1:1}" \
            -DDEMO_HIT_MAP="${mode:2:1}" -DTUI_SCREEN_WIDTH_PROFILE="${mode:3:1}" \
            -DTUI_SCREEN_GLYPH_BYTES="$glyph"
        "$sim" "tools/out/29-tui-canvas-$chip.elf" "${args[@]}" --warp --run-ms 450 \
            --exit-on-uart '<DONE>' --uart0-out "$tmp/out" > "$tmp/log" 2>&1 ||
            { tail "$tmp/log"; cat "$tmp/out"; exit 1; }
        grep '^setup' "$tmp/out"
        grep -q '^PASS' "$tmp/out" && grep -q 'lefright' "$tmp/out" || { cat "$tmp/out"; exit 1; }
        if [[ $glyph == 12 ]]; then grep -q '👩‍💻' "$tmp/out"; fi
    done
done
