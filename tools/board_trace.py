"""Check digital CSV exports against a Protoduino probe and its UART report."""
import argparse
import csv
from math import isfinite
from pathlib import Path
import re
from statistics import median

import board_uart


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def rows(path, channels):
    """Normalized seconds and digital levels. Accept sampled and change-only CSVs."""
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.reader(stream, skipinitialspace=True)
        header = [s.strip() for s in next(reader, ())]
        require(header and header[0] in ("time_s", "Time [s]"), "first column must be time_s")
        require(all(header.count(key) == 1 for key in channels), f"expected columns {channels}")
        columns = [header.index(key) for key in channels]
        last, previous = None, None
        for line, row in enumerate(reader, 2):
            require(len(row) == len(header), f"row {line}: missing channels or extra fields")
            t = float(row[0])
            require(isfinite(t) and (last is None or t > last), f"row {line}: invalid timestamp")
            last = t
            bits = tuple(row[i].strip() for i in columns)
            require(all(x in ("0", "1") for x in bits), f"row {line}: non-binary level")
            if bits != previous:
                yield t, tuple(map(int, bits))
                previous = bits
        require(last is not None, "no samples")


def check_i2c(samples, data, address, reg):
    # The last rising edge before repeated START or STOP is setup, not data.
    expected = list("S000P")
    for i in range(2):
        expected.extend(f"S{address << 1:08b}0{reg + i:08b}01S{(address << 1) | 1:08b}0"
                        f"{data[2*i]:08b}0{data[2*i+1]:08b}10P")
    old = held = edge = start = None
    pos = 0
    for t, pins in samples:
        scl, sda = pins
        if old is None:
            require(pins == (1, 1), "begin before the clock hold with both lines released")
        elif scl != old[0]:
            if edge is not None:
                require(t - edge >= 5e-6 - 1e-12, f"{t:g}s: short SCL pulse")
            edge = t
            if scl:
                require(old[1] == sda, f"{t:g}s: SDA changed at rising SCL")
                if held is None:
                    require(start is not None and sda == 1 and pos == 0, "missing initial clock hold")
                    held = t - start
                    require(held >= 0.001, "clock hold shorter than timeout")
                else:
                    require(pos < len(expected) and expected[pos] == str(sda),
                            f"{t:g}s: wrong I2C data or ACK at symbol {pos}")
                    pos += 1
            elif held is None:
                require(sda == 1, "SDA low during clock hold")
                start = t
            else:
                require(pos < len(expected) and expected[pos] in "01", "unexpected falling SCL")
        elif scl and sda != old[1]:
            kind = "P" if sda else "S"
            require(held is not None and pos < len(expected) and expected[pos] == kind,
                    f"{t:g}s: unexpected START or STOP at symbol {pos}")
            pos += 1
        old = pins
    require(pos == len(expected) and old == (1, 1), "incomplete I2C sequence or missing STOP")
    return f"SCL hold {held*1e6:.1f} us, 3 recovery clocks, 2 repeated STARTs, final NACKs and STOPs"


def check_spi(samples, native, resolution_ns=0):
    """Decode both lines on the sample edge, including the cancelled prefix."""
    old = active = None
    frame = edges = bits = cancelled = 0
    fastest = 0
    for t, pins in samples:
        sck, tx, rx, a, b = pins
        require(a or b, f"{t:g}s: both chip selects active")
        select = None if a and b else int(not b)
        if old is None:
            require(select is None, "begin before chip select")
        elif active != select:
            require(old[0] == sck, f"{t:g}s: ambiguous select and clock edge")
            if active is None:
                require(frame < 9 and select == frame % 2, f"{t:g}s: unexpected client")
                i = max(frame - 1, 0)
                mode = (i + (i >> 2)) & 3
                idle, late = mode >> 1, mode & 1
                require(sck == idle, f"{t:g}s: wrong idle clock for mode {mode}")
                limit = (125000 if native else 5000) << (i & 3)
                edges = bits = 0
                last_edge = None
            else:
                require(select is None, f"{t:g}s: no gap between clients")
                if frame == 0:
                    require(0 < edges < 16 if native else edges == 6,
                            f"expected cancellation inside a byte, got {edges} edges")
                    cancelled = edges
                else:
                    require(sck == idle and edges == 32 and bits == 16,
                            f"frame {frame}: incomplete exchange or clock left active")
                frame += 1
            active = select
        elif active is not None and old[0] != sck:
            if last_edge is not None:
                dt = t - last_edge
                require(0 <= resolution_ns * 1e-9 <= 0.05 / limit, "use at least 20 samples per SPI bit")
                require(dt + resolution_ns * 1e-9 + 1e-12 >= 0.5 / limit,
                        f"{t:g}s: SCK exceeds {limit} Hz on frame {frame}")
                fastest = max(fastest, 0.5 / dt)
            last_edge = t
            edges += 1
            if (sck == idle) == bool(late):
                require(old[1:3] == pins[1:3], f"{t:g}s: data changed at sampling edge")
                require(bits < (16 if frame else 8), f"{t:g}s: surplus clocks")
                byte = (0x96, 0x53)[bits // 8] if frame else 0xd6
                shift = bits % 8 if i >= 4 else 7 - bits % 8
                require(tx == rx == ((byte >> shift) & 1),
                        f"{t:g}s: wrong MOSI/MISO at frame {frame} bit {bits}")
                bits += 1
        old = pins
    require(active is None and frame == 9, "incomplete SPI sequence")
    return f"cancelled after {cancelled} edges, 8 exchanges, shortest half-cycle implies {fastest:.0f} Hz"


def check_uart(samples, raw, speed):
    """Match the transitions of every 8N1 character. Allow idle gaps between bytes."""
    source = iter(samples)
    require(next(source, (0, ()))[1] == (1,), "begin with UART TX idle high")
    periods = []
    previous_start = None
    for index, value in enumerate(raw):
        start, level = next(source, (0, ()))
        require(level == (0,) and (previous_start is None or (start - previous_start) * speed >= 9.5),
                f"byte {index}: missing start or short stop bit")
        previous_start = start
        previous = 0
        for bit in range(1, 10):
            want = (value >> (bit - 1)) & 1 if bit < 9 else 1
            if want != previous:
                t, level = next(source, (0, ()))
                require(level == (want,) and abs((t - start) * speed - bit) < 0.45,
                        f"byte {index}: unexpected bit {bit} or line rate")
                previous = want
                last_period = (t - start) / bit
        periods.append(last_period)
    require(next(source, None) is None, "extra UART data after report")
    return f"{len(raw)} bytes, measured {1/median(periods):.0f} baud, requested {speed}"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bus", choices=("i2c", "spi", "gpio", "uart"))
    parser.add_argument("csv", type=Path)
    parser.add_argument("--uart", required=True, type=Path, help="raw report from the same run")
    parser.add_argument("--chip", required=True, choices=("atmega328p", "atmega2560", "rp2040", "rp2350"))
    parser.add_argument("--reference", type=Path, help="UART2 simulator control for the uart probe")
    parser.add_argument("--resolution-ns", type=int, default=0, help="one analyzer sample, SPI only")
    parser.add_argument("--address", type=lambda s: int(s, 0), default=0x48)
    parser.add_argument("--register", type=lambda s: int(s, 0), default=3)
    args = parser.parse_args()
    try:
        raw = args.uart.read_bytes()
        if args.bus == "uart":
            require(args.reference is not None, "supply the corresponding --reference")
            require(not args.reference.samefile(args.uart), "the recording points to its own reference")
            ref = board_uart.decode(args.reference.read_bytes(), chip=args.chip)
            board_uart.compare(ref, raw)
            result = check_uart(rows(args.csv, ["TX"]), raw, ref.speed)
        else:
            prefix = f"PINS {args.chip} {args.bus.upper()} ".encode()
            require(raw.startswith(prefix), "expected a matching PINS report from the physical probe")
            report = re.fullmatch(rb"([0-9 ]+)\nPASS\n<DONE>", raw[len(prefix):])
            require(report, "missing or failed UART report")
            values = list(map(int, report[1].split()))
            if args.bus == "i2c":
                require(8 <= args.address < 120 and 0 <= args.register < 255, "invalid address or register")
                require(len(values) == 6 and values[0] == 3 and max(values[1:5]) <= 255,
                        "expected recovery count and four I2C bytes")
                result = check_i2c(rows(args.csv, ["SCL", "SDA"]), values[1:5], args.address, args.register)
            else:
                require(len(values) == 3 and values[:2] == [8, 0x96], "expected 8 transfers and first RX 0x96")
                result = check_spi(rows(args.csv, ["SCK", "MOSI", "MISO", "CS_A", "CS_B"]),
                                   args.bus == "spi", args.resolution_ns)
            result += f", longest probe step {values[-1]} us"
        print(f"PASS {args.chip} {args.bus}: {result}")
    except (OSError, ValueError, csv.Error) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
