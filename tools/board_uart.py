"""Check a simulated reference, saved capture, or read-only UART recording."""
import argparse
from pathlib import Path
import re
import time
from typing import NamedTuple


class Reading(NamedTuple):
    frames: bytes
    speed: int
    latency: int
    scans: int
    waits: int
    passes: int
    chip: str
    hz: int


def decode(raw, baud=None, peer=None, chip=None):
    raw.decode("utf-8", errors="strict")
    frames, delimiter, report = raw.partition(b"<C>")
    match = re.fullmatch(rb"\nUART(?:2 (atmega2560|rp2040|rp2350) (\d+))? "
                         rb"(\d+) (\d+) (\d+) (\d+) (\d+) (\d+)\nPASS\n<DONE>", report)
    if not delimiter or not match:
        raise ValueError("missing or malformed UART report")
    first, separator, last = frames.partition(b"<A><B>")
    if not separator or b"Count 0" not in first or "Temperature °C".encode() not in first:
        raise ValueError("missing first frame or nonempty idle frame")
    if len(first) > 800 or last != b"\x1b[3;8H1":
        raise ValueError("unexpected frame size or digit update")
    target = (match[1] or b"").decode()
    hz = int(match[2] or 0)
    speed, events, waits, latency, scans, passes = map(int, match.groups()[2:])
    if chip is not None and target != chip:
        raise ValueError(f"expected {chip}, got {target or 'an unlabelled legacy recording'}")
    if target and (not 0 < hz < 2**32 or (target == "atmega2560" and passes)):
        raise ValueError("invalid target clock or core count")
    if not 4800 <= speed <= 1000000 or (baud is not None and speed != baud):
        raise ValueError("unexpected baud rate")
    if events != 36 + waits or not latency or not scans or max(events, latency, scans, passes) >= 2**32:
        raise ValueError("inconsistent event count or timing")
    if peer is not None and bool(passes) != bool(peer):
        raise ValueError("unexpected second-core activity")
    return Reading(frames, speed, latency, scans, waits, passes, target, hz)


def record(port, baud, seconds):
    import serial  # pyserial is only needed with --port
    data = bytearray()
    with serial.Serial(port, baud, timeout=0.1) as uart:
        print("Recording UART0. Reset the board now if required.", flush=True)
        end = time.monotonic() + seconds
        while len(data) < 2048 and time.monotonic() < end:
            data.extend(uart.read(128))
            if b"<DONE>" in data:
                break
    return bytes(data)


def describe(label, result):
    _, speed, latency, scans, waits, passes, chip, hz = result
    target = f"{chip} {hz} Hz" if chip else "legacy, target and scan overlap unknown"
    print(f"{label} {target}, {speed} baud, max event delay {latency} us, scans {scans} us, "
          f"{waits} TX waits, {passes} peer passes")


def save_recording(args, speed):
    if args.save.exists():
        raise FileExistsError(args.save)
    raw = record(args.port, speed, args.timeout)
    with args.save.open("xb") as output:
        output.write(raw)
    return raw


def compare(ref, raw):
    if not ref.chip:
        raise ValueError("rebuild the UART2 reference before comparing captures")
    actual = decode(raw, ref.speed, bool(ref.passes), ref.chip)
    if ref.hz != actual.hz:
        raise ValueError(f"expected {ref.hz} Hz, got {actual.hz} Hz")
    if ref.frames != actual.frames:
        raise ValueError("terminal output differs from the reference")
    return actual


def matrix(references, captures):
    """Compare the full campaign. The caller supplies the source of each recording."""
    print("target baud peer event_us delta_us scan_us delta_us waits peer_passes")
    for chip in ("atmega2560", "rp2040", "rp2350"):
        dual = int(chip != "atmega2560")
        cases = [(rate, dual) for rate in (9600, 115200, 1000000)]
        if dual:
            cases.append((115200, 0))
        for rate, peer in cases:
            name = f"board_uart-{chip}-{rate}-p{peer}.bin"
            src, dst = references / name, captures / name
            if src.samefile(dst):
                raise ValueError(f"{name} points to its own reference")
            try:
                ref = decode(src.read_bytes(), rate, peer, chip)
                out = compare(ref, dst.read_bytes())
            except ValueError as error:
                raise ValueError(f"{name}: {error}") from error
            print(chip, rate, peer, out.latency, f"{out.latency - ref.latency:+d}",
                  out.scans, f"{out.scans - ref.scans:+d}", out.waits, out.passes)
    print("PASS 11 comparisons. Recording provenance must be verified separately.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, nargs="?")
    parser.add_argument("--bus-report", action="store_true", help="record a PINS report at 9600 baud")
    parser.add_argument("--baud", type=int)
    parser.add_argument("--peer", type=int, choices=(0, 1))
    parser.add_argument("--chip", choices=("atmega2560", "rp2040", "rp2350"))
    inputs = parser.add_mutually_exclusive_group()
    inputs.add_argument("--capture", type=Path, help="existing raw UART recording")
    inputs.add_argument("--port", help="UART0 device, requires pyserial and --save")
    inputs.add_argument("--matrix", type=Path, help="compare two directories of 11 named UART2 files")
    parser.add_argument("--save", type=Path, help="new file for the raw UART bytes")
    parser.add_argument("--timeout", type=float, default=15)
    args = parser.parse_args()
    if bool(args.port) != bool(args.save) or not 0 < args.timeout <= 300:
        parser.error("use --port with --save and a positive timeout up to 300 seconds")
    try:
        if args.bus_report:
            if not args.port or args.reference or args.baud or args.chip or args.peer is not None:
                parser.error("--bus-report takes --port and --save without a reference")
            raw = save_recording(args, 9600)
            if not re.fullmatch(rb"PINS (?:atmega328p|atmega2560|rp2040|rp2350) "
                                rb"(?:I2C|SPI|GPIO) [0-9 ]+\nPASS\n<DONE>", raw):
                raise ValueError(f"missing or failed PINS report, saved raw bytes in {args.save}")
            print(raw.decode("ascii"))
            return
        if not args.reference:
            parser.error("supply a simulator reference or use --bus-report")
        if args.matrix:
            if args.baud is not None or args.peer is not None or args.chip:
                parser.error("--matrix checks every target, baud and peer setting")
            return matrix(args.reference, args.matrix)
        ref = decode(args.reference.read_bytes(), args.baud, args.peer, args.chip)
        describe("Reference", ref)
        if args.port:
            if not ref.chip:
                raise ValueError("rebuild the UART2 reference before recording")
            raw = save_recording(args, ref.speed)
        elif args.capture:
            if args.reference.samefile(args.capture):
                raise ValueError("the recording points to its own reference")
            raw = args.capture.read_bytes()
        else:
            return
        actual = compare(ref, raw)
        describe("Capture", actual)
        print(f"PASS identical terminal bytes, event delay {actual.latency - ref.latency:+d} us, "
              f"scan time {actual.scans - ref.scans:+d} us versus reference")
    except (OSError, ValueError, ImportError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
