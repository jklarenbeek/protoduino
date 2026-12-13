# Decode the GPIO example from Protosim --pin-log transitions.
# A samples on the leading rising edge (mode 0, MSB first).
# B samples on the trailing rising edge (mode 3, LSB first).
function check(condition) {
    if (!condition) {
        print "Unexpected SPI trace at", $0 > "/dev/stderr"
        failed = 1
        exit 1
    }
}
$1 == "[PIN]" {
    split($2, signal, "=")
    pin = signal[1]
    level = signal[2] + 0
    if (pin == a || pin == b) {
        if (!level) {
            check(!active && (frames == 0 ? pin == a : pin == b))
            check(clock == frames)
            active = pin
            edges = 0
        } else if (active) {
            check(pin == active && edges == 64 && clock == frames)
            active = ""
            ++frames
        }
    } else if (pin == mosi) {
        data = level
    } else if (pin == sck) {
        clock = level
        if (!active) next
        ++edges
        if (clock) {
            if (active == a) value = value * 2 + data
            else value += data * (2 ^ (bits % 8))
            if (++bits % 8 == 0) {
                sent = sent sprintf("%02x", value)
                value = 0
            }
        }
    }
}
END {
    if (!failed) check(!active && frames == 2 && bits == 64 && sent == "53504920e29c930a")
}
