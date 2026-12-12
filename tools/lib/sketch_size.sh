#!/usr/bin/env bash
# Count a section at its load address in flash and its run address in RAM.
# Even read-only initializers can be copied to RAM. Berkeley size loses
# that distinction and includes unrelated address spaces in its totals.
set -eu
case "$1" in
    avr)
        objdump=avr-objdump
        # AVR ELF tags SRAM at 0x800000, EEPROM at 0x810000, then fuses.
        flash_start=0 flash_end=0x800000 ram_start=0x800000 ram_end=0x810000 ;;
    rp2)
        objdump=arm-none-eabi-objdump
        flash_start=0x10000000 flash_end=0x20000000 ram_start=0x20000000 ram_end=0x30000000 ;;
    *) echo "usage: $0 avr|rp2 sketch.elf" >&2; exit 2 ;;
esac
sections=$(LC_ALL=C "$objdump" -wh "$2")
flash=0 ram=0 main_ram=0
while read -r index section size vma lma offset align flags; do
    [[ "$index" =~ ^[0-9]+$ && "$flags" == *ALLOC* ]] || continue
    # Pico SDK linker reservations describe minimum heap and stack sizes.
    case "$1:$section" in rp2:.heap|rp2:.stack_dummy|rp2:.stack1_dummy) continue ;; esac
    if [[ "$flags" == *LOAD* ]] && (( 16#$lma >= flash_start && 16#$lma < flash_end )); then
        flash=$((flash + 16#$size))
    fi
    if (( 16#$vma >= ram_start && 16#$vma < ram_end )); then
        case "$1:$section" in
            avr:*|rp2:.scratch_x|rp2:.scratch_y) ram=$((ram + 16#$size)) ;;
            # Main RAM grows from its origin up to the heap. Include
            # alignment holes before .bss. Scratch banks are separate.
            rp2:*) end=$((16#$vma + 16#$size - ram_start))
                   if (( 16#$size && end > main_ram )); then main_ram=$end; fi ;;
        esac
    fi
done <<< "$sections"
if (( !flash )); then
    echo "no flash sections found in $2 for $1" >&2
    exit 1
fi
name=${2##*/}
printf '%-28s flash %6d B   RAM %6d B\n' "${name%.elf}" "$flash" "$((ram + main_ram))"
