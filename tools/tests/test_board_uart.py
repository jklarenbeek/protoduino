"""Host checks for target selection and UART capture validation."""
import contextlib
import io
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import board_uart as uart


def report(chip="rp2040", rate=115200, passes=32):
    hz = {"rp2040": 125000000, "rp2350": 150000000, "atmega2560": 16000000}[chip]
    return ("Temperature °C Count 0<A><B>\x1b[3;8H1<C>\n"
            f"UART2 {chip} {hz} {rate} 39 3 237 1328 {passes}\nPASS\n<DONE>").encode()


class UART(unittest.TestCase):
    def test_identity(self):
        ref = uart.decode(report(passes=0))
        for raw in (report("atmega2560", passes=0), report("rp2350", passes=0),
                    report(passes=0).replace(b"125000000", b"120000000"),
                    report(rate=9600, passes=0), report()):
            with self.assertRaises(ValueError):
                uart.compare(ref, raw)
        legacy = report().replace(b"UART2 rp2040 125000000", b"UART")
        self.assertFalse(uart.decode(legacy).chip)
        with self.assertRaises(ValueError):
            uart.compare(uart.decode(legacy), legacy)

    def test_checks_and_deltas(self):
        raw = report()
        ref = uart.decode(raw)
        other = raw.replace(b"39 3 237 1328 32", b"38 2 246 1299 30")
        self.assertEqual(uart.compare(ref, other).scans, 1299)
        for a, b in ((b"39", b"40"), (b"32\nPASS", b"0\nPASS"), (b"237", b"0"),
                     (b"<A>", b"!<A>"), (b"<B>", b".<B>"), (b"8H", b"9H"),
                     (b"\xc2", b"\xff"), (b"PASS", b"FAIL"), (b"<DONE>", b"")):
            with self.assertRaises(ValueError, msg=str(a)):
                uart.compare(ref, raw.replace(a, b))

    def test_matrix(self):
        with tempfile.TemporaryDirectory() as root, contextlib.redirect_stdout(io.StringIO()):
            a, b = Path(root) / "refs", Path(root) / "copies"
            a.mkdir()
            b.mkdir()
            for chip in ("atmega2560", "rp2040", "rp2350"):
                for rate in (9600, 115200, 1000000):
                    for peer in ([0] if chip == "atmega2560" else [1, 0] if rate == 115200 else [1]):
                        name = f"board_uart-{chip}-{rate}-p{peer}.bin"
                        for directory in (a, b):
                            (directory / name).write_bytes(report(chip, rate, peer * 30))
            uart.matrix(a, b)
            with self.assertRaises(ValueError):
                uart.matrix(a, a)
            (b / name).unlink()
            with self.assertRaises(FileNotFoundError):
                uart.matrix(a, b)


if __name__ == "__main__":
    unittest.main()
