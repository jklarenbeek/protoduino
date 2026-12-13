"""Check a simulated reference, saved capture, or read-only UART recording."""
import argparse
from pathlib import Path
import re
import time


def decode(raw, baud=None, peer=None):
    raw.decode("utf-8", errors="strict")
    frames, delimiter, report = raw.partition(b"<C>")
    match = re.fullmatch(rb"\nUART (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)\nPASS\n<DONE>", report)
    if not delimiter or not match:
        raise ValueError("missing or malformed UART report")
    first, separator, last = frames.partition(b"<A><B>")
    if not separator or b"Count 0" not in first or "Temperature °C".encode() not in first:
        raise ValueError("missing first frame or nonempty idle frame")
    if len(first) > 800 or last != b"\x1b[3;8H1":
        raise ValueError("unexpected frame size or digit update")
    speed, events, waits, latency, scans, passes = map(int, match.groups())
    if not speed or (baud is not None and speed != baud):
        raise ValueError("unexpected baud rate")
    if events != 36 + waits or latency == 0 or scans == 0:
        raise ValueError("inconsistent event count or timing")
    if peer is not None and bool(passes) != bool(peer):
        raise ValueError("unexpected second-core activity")
    return frames, speed, latency, scans, waits, passes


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
    _, speed, latency, scans, waits, passes = result
    print(f"{label} {speed} baud, max event delay {latency} us, scans {scans} us, "
          f"{waits} TX waits, {passes} peer passes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("--baud", type=int)
    parser.add_argument("--peer", type=int, choices=(0, 1))
    inputs = parser.add_mutually_exclusive_group()
    inputs.add_argument("--capture", type=Path, help="existing raw UART recording")
    inputs.add_argument("--port", help="UART0 device, requires pyserial and --save")
    parser.add_argument("--save", type=Path, help="new file for the raw UART bytes")
    parser.add_argument("--timeout", type=float, default=15)
    args = parser.parse_args()
    if bool(args.port) != bool(args.save) or not 0 < args.timeout <= 300:
        parser.error("use --port with --save and a positive timeout up to 300 seconds")
    try:
        ref = decode(args.reference.read_bytes(), args.baud, args.peer)
        describe("Reference", ref)
        if args.port:
            if args.save.exists():
                raise FileExistsError(args.save)
            raw = record(args.port, ref[1], args.timeout)
            with args.save.open("xb") as output:
                output.write(raw)
        elif args.capture:
            raw = args.capture.read_bytes()
        else:
            return
        actual = decode(raw, ref[1], bool(ref[-1]))
        if ref[0] != actual[0]:
            raise ValueError("terminal output differs from the reference")
        describe("Capture", actual)
        print(f"PASS identical terminal bytes, event delay {actual[2] - ref[2]:+d} us, "
              f"scan time {actual[3] - ref[3]:+d} us versus reference")
    except (OSError, ValueError, ImportError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
