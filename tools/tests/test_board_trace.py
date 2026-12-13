"""Run the sketch's GPIO paths on the host. Alter captures to exercise rejection."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import board_trace as trace

ROOT = Path(__file__).resolve().parents[2]


def capture(directory, mode, columns):
    exe = directory / f"model{mode}"
    csv = exe.with_suffix(".csv")
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++11", "-O2", "-Isrc",
                    "-Wall", "-Wextra", "-Werror", "-pedantic", f"-DBOARD_BUS={mode}",
                    "tools/tests/board_lines.cpp", "-o", str(exe)], cwd=ROOT, check=True)
    with csv.open("wb") as stream:
        run = subprocess.run([str(exe)], stdout=stream, stderr=subprocess.PIPE, check=True)
    if not run.stderr.endswith(b"\nPASS\n<DONE>"):
        raise ValueError(run.stderr)
    return list(trace.rows(csv, columns))


def uart_edges(raw, rate):
    yield -1 / rate, (1,)
    last = 1
    for i, byte in enumerate(raw):
        for j in range(10):
            bit = (((byte << 1) | 512) >> j) & 1
            if bit != last:
                yield (i * 10 + j) / rate, (bit,)
                last = bit


class Trace(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as root:
            cls.i2c = capture(Path(root), 1, ["SCL", "SDA"])
            cls.spi = capture(Path(root), 3, ["SCK", "MOSI", "MISO", "CS_A", "CS_B"])

    def test_i2c(self):
        data = [0xa5, 0xc3, 0x5a, 0x3c]
        trace.check_i2c(self.i2c, data, 0x48, 3)
        for args in ((data, 0x49, 3), (data, 0x48, 2), ([0]*4, 0x48, 3)):
            with self.assertRaises(ValueError):
                trace.check_i2c(self.i2c, *args)
        # Every rising clock and START/STOP matters. A simultaneous SDA
        # change on a falling clock can legitimately coalesce two rows.
        for i, (_, (scl, _)) in enumerate(self.i2c):
            if not scl:
                continue
            with self.assertRaises(ValueError, msg=f"I2C transition {i}"):
                trace.check_i2c(self.i2c[:i] + self.i2c[i+1:], data, 0x48, 3)

    def test_spi(self):
        trace.check_spi(self.spi, False)
        # The hardware controller runs the same sequence with ceilings 25x higher.
        fast = [(t / 25, pins) for t, pins in self.spi]
        trace.check_spi(fast, True)
        with self.assertRaisesRegex(ValueError, "exceeds"):
            trace.check_spi(fast, False)
        with self.assertRaisesRegex(ValueError, "both chip selects"):
            trace.check_spi([(0, (0, 0, 0, 0, 0))], False)
        with self.assertRaises(ValueError):
            trace.check_spi(self.spi[:-1], False)
        with self.assertRaisesRegex(ValueError, "wrong MOSI/MISO"):
            trace.check_spi([(t, (clk, tx, rx ^ (not b), a, b))
                             for t, (clk, tx, rx, a, b) in self.spi], False)
        # Extend the cancelled transfer to a whole byte without releasing CS.
        i = next(i for i, (_, pins) in enumerate(self.spi[2:], 2) if pins[3:] == (1, 1))
        t = self.spi[i-1][0]
        extra = []
        for j in range(10):
            bit = (0xd6 >> (4 - j // 2)) & 1
            extra.append((t + (2*j + 1)*0.00005, (j % 2, bit, bit, 0, 1)))
            extra.append((t + (2*j + 2)*0.00005, (1 - j % 2, bit, bit, 0, 1)))
        with self.assertRaisesRegex(ValueError, "inside a byte"):
            trace.check_spi(self.spi[:i] + extra + [(t + 0.0011, (0, 0, 0, 1, 1))], True)

    def test_uart(self):
        raw = bytes(range(256))
        trace.check_uart(uart_edges(raw, 117647), raw, 115200)
        for capture in (uart_edges(raw, 9600), uart_edges(raw[:-1], 115200),
                        uart_edges(raw + b"!", 115200), uart_edges(raw[::-1], 115200)):
            with self.assertRaises(ValueError):
                trace.check_uart(capture, raw, 115200)

    def test_csv(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "raw.csv"
            path.write_text("Time [s],unused,TX\n-0.1,0,1\n0.0,1,1\n0.1,0,0\n")
            self.assertEqual(list(trace.rows(path, ["TX"])), [(-0.1, (1,)), (0.1, (0,))])
            for bad in ("0,1\n0,0", "nan,1", "1,2", "1", "0,1\n-1,0"):
                path.write_text("time_s,TX\n" + bad)
                with self.assertRaises(ValueError):
                    list(trace.rows(path, ["TX"]))


if __name__ == "__main__":
    unittest.main()
