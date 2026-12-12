#!/usr/bin/env bash
# Observe the stack during module loading on the same kernels as test_systems.
set -euo pipefail
cd "$(dirname "$0")/.."
sim="${PROTOSIM:-../protosim/bin/protosim}"
tmp=$(mktemp -d)
trap 'if [[ -f "$tmp/line" ]]; then tail -16 "$tmp/line" >&2; fi' ERR
trap 'rm -rf -- "$tmp"' EXIT

cat > "$tmp/check.c" <<'EOF'
#include <sys/module.h>
PROCESS_DEFINE(weigh, "weigh", 3, uint8_t payload[SLOT_BYTES - sizeof(struct process)];);
PROCESS_THREAD(weigh, ev, data) {
  PROCESS_BEGIN();
  PROCESS_END();
}
MODULE(weigh);
EOF

check_slot() {
    local limit=$1
    local cmd=(node tools/module.mjs "$kernel" "$tmp/check.c" 0 -o "$tmp/check.elf")
    "${cmd[@]}" -DSLOT_BYTES="$limit" > "$tmp/report"
    grep -F "$limit of $limit bytes of RAM" "$tmp/report"
    cp "$tmp/check.elf" "$tmp/good.elf"
    if "${cmd[@]}" -DSLOT_BYTES="$((limit+1))" > "$tmp/report" 2>&1; then
        echo "accepted an oversized process" >&2
        exit 1
    fi
    grep -F "needs $((limit+1)) bytes of RAM, a slot of this kernel holds $limit" "$tmp/report"
    cmp "$tmp/good.elf" "$tmp/check.elf"
}

symbol() {
    awk -v sym="$1" '$3 == sym { print "0x" $1; found=1 } END { exit !found }' "$tmp/nm"
}

for chip in attiny85 atmega328p atmega2560; do
    kernel="tools/out/loader_stack-$chip.elf"
    if [[ $chip == attiny85 ]]; then
        starts=6  # four kernel processes and two modules
        AVR_CALL_PROLOGUES=1 bash tools/build_sketch.sh "$chip" 8000000 tools/tests/loader_stack.ino
        check_slot 40
    else
        starts=8  # also start the load process for each transfer
        bash tools/build_sketch.sh "$chip" 16000000 tools/tests/loader_stack.ino
        check_slot 48
    fi
    avr-nm "$kernel" > "$tmp/nm"
    if grep -Eq ' [BbDdTt] (__brkval|malloc)$' "$tmp/nm"; then
        echo "stack check requires a kernel without heap users" >&2
        exit 1
    fi
    start=$(symbol __heap_start)
    top=$(symbol __stack)
    low=$((start & 0xffff))
    length=$((top + 1 - low))
    pc=$(symbol process_new)
    dump="-b $pc --dump-sram $low:$length"
    node tools/module.mjs "$kernel" upper 0 -o "$tmp/upper.elf"
    if [[ $chip == attiny85 ]]; then
        # Emulate an older tool that allowed a 41-byte process. The port
        # should reject the file before sending a page to the chip.
        node --input-type=module - "$tmp/check.elf" <<'EOF'
import fs from 'node:fs';
import { readElf } from './tools/lib/elf.mjs';
const file = process.argv[2], elf = readElf(file), text = elf.section('.text');
const type = elf.symbols.find(s => s.name === 'process_type_weigh');
const bytes = fs.readFileSync(file);
bytes[text.offset + type.value - text.addr + 4]++;
fs.writeFileSync(file, bytes);
EOF
        node tools/module.mjs "$kernel" blink 1 -DBLINK_CONF_BIT=4 -o "$tmp/blink.elf"
        node tools/port.mjs "$kernel" --sim-log "$tmp/sim" \
            --sim "$sim $kernel -m $chip -f 8000000 --soft-uart B0,B1,9600 --reset-cause pin $dump" \
            door expect:"SELFPRGEN fuse: programmed" \
            "get 0 $tmp/check.elf" expect:"needs 41 bytes of RAM" \
            "get 0 $tmp/upper.elf" mods expect:"0 upper +" \
            "get 1 $tmp/blink.elf" mods expect:"1 blink +" > "$tmp/line"
        if grep -F "[sent $tmp/check.elf" "$tmp/line"; then exit 1; fi
    else
        if [[ $chip == atmega328p ]]; then boot=0x7800; else boot=0x3f000; fi
        OUT="$tmp" boot/build.sh "boot-$chip" "$chip" default -DBOOT_CONF_LOAD_SERVICE=1
        avr-strip -o "$tmp/kernel.elf" "$kernel"
        node tools/module.mjs "$kernel" vcc 1 -o "$tmp/vcc.elf"
        node tools/talk.mjs --sim-log "$tmp/sim" \
            --sim "$sim $tmp/boot-$chip.elf -m $chip --reset-vector $boot $dump" \
            send:"$tmp/kernel.elf" wait:0.5 mods expect:"0 (free)" \
            "get 0" send:"$tmp/upper.elf" mods expect:"0 upper +" \
            "join upper serial:0" "write upper hello" expect:HELLO \
            "get 1" send:"$tmp/vcc.elf" mods expect:"1 vcc +" > "$tmp/line"
    fi

    # The final snapshot includes both transfers. Untouched locals and
    # other interrupt timings can make the actual stack requirement larger.
    awk -v expected="$length" -v chip="$chip" -v starts="$starts" '
      /^\[DBG\] --- SRAM / { hits++; n=clean=dirty=0; next }
      /^  [[:xdigit:]]+:/ {
        for (i=2; i<=NF && $i ~ /^[[:xdigit:]][[:xdigit:]]$/; i++) {
          n++
          if ($i != "a5") dirty=1
          if (!dirty) clean++
        }
      }
      END {
        if (hits < starts || n != expected || !dirty || !clean) {
          print "invalid stack watermark:", hits, "samples,", n, "bytes,", clean, "untouched"
          exit 1
        }
        printf "PASS %s, %d samples, %d of %d B touched, %d B untouched\n", chip, hits, n-clean, n, clean
      }' "$tmp/sim"
done
