"""Pack the standard board campaign, converting and checking images entirely offline."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile
import zipfile

from board_uart import decode

ROOT = Path(__file__).resolve().parents[1]
FAMILY = {"rp2040": ("rp2040", 0xe48bff56), "rp2350": ("rp2350-arm-s", 0xe48bff59)}
UF2_END = struct.pack("<I", 0x0ab16f30)


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def convert(elf, chip, tmp):
    """Check that the actual flash bytes survived conversion, including the UF2 family."""
    rp = chip in FAMILY
    tool = "arm-none-eabi-objcopy" if rp else "avr-objcopy"
    raw = tmp / "flash.bin"
    subprocess.run([tool, "-O", "binary", elf, raw], check=True)
    flash = raw.read_bytes()
    require(chip.encode() in flash, f"{elf}: missing target label")
    if elf.name.startswith("board_bus-"):
        bus = elf.stem.split("-")[2]
        require(b"PINS \0" in flash and f" {bus}\0".encode() in flash,
                f"{elf}: missing physical probe signature")
    else:
        require(b"UART2 " in flash, f"{elf}: rebuild the UART2 sketch")

    if not rp:
        dest, check = tmp / "image.hex", tmp / "check.bin"
        subprocess.run([tool, "-O", "ihex", elf, dest], check=True)
        subprocess.run([tool, "-I", "ihex", "-O", "binary", dest, check], check=True)
        require(flash == check.read_bytes(), f"{elf}: Intel HEX mismatch")
        return ".hex", dest.read_bytes()

    dest = tmp / "image.uf2"
    family, ident = FAMILY[chip]
    # Match pico_add_uf2_output for an A2-compatible Pico 2 build (RP2350-E10).
    extra = ["--abs-block"] if chip == "rp2350" else []
    subprocess.run(["picotool", "uf2", "convert", "--quiet", elf, dest,
                    "--family", family, *extra], check=True)
    buf = dest.read_bytes()
    image = buf
    if extra:
        require(len(buf) >= 512 and struct.unpack_from("<8I", buf) ==
                (0x0a324655, 0x9e5d5157, 0xa000, 0x10ffff00, 256, 0, 2, 0xe48bff57)
                and buf[508:512] == UF2_END, f"{elf}: missing RP2350 compatibility block")
        image = buf[512:]
    count = (len(flash) + 255) // 256
    require(len(image) == 512 * count, f"{elf}: unexpected UF2 extent")
    for i in range(count):
        block = image[512*i:512*(i+1)]
        header = (0x0a324655, 0x9e5d5157, 0x2000, 0x10000000 + i*256, 256, i, count, ident)
        page = flash[i*256:(i+1)*256]
        require(struct.unpack_from("<8I", block) == header and block[508:] == UF2_END
                and block[32:32+len(page)] == page, f"{elf}: invalid UF2 page {i}")
    return ".uf2", buf


def pack(src, out, tmp):
    files = {"README.md": (ROOT / "docs/board-verification.md").read_bytes()}
    for name in ("board_uart.py", "board_trace.py"):
        files[f"tools/{name}"] = (ROOT / "tools" / name).read_bytes()
    for chip in ("atmega328p", "atmega2560", *FAMILY):
        probes = [f"board_bus-{chip}-{bus}-pins" for bus in ("I2C", "SPI", "GPIO")]
        if chip != "atmega328p":
            peer = int(chip in FAMILY)
            cases = [(rate, peer) for rate in (9600, 115200, 1000000)]
            if peer:
                cases.append((115200, 0))
            for rate, dual in cases:
                name = f"board_uart-{chip}-{rate}-p{dual}"
                reference = (src / f"{name}.bin").read_bytes()
                decode(reference, rate, dual, chip)
                files[f"references/{name}.bin"] = reference
                probes.append(name)
        for name in probes:
            suffix, data = convert(src / f"{name}.elf", chip, tmp)
            files[f"firmware/{chip}/{name}{suffix}"] = data
    hashes = "".join(f"{hashlib.sha256(data).hexdigest()}  {name}\n" for name, data in files.items())
    with zipfile.ZipFile(out, "x", compression=zipfile.ZIP_DEFLATED) as kit:
        for name, data in files.items():
            kit.writestr(name, data)
        kit.writestr("SHA256SUMS", hashes)
    print(f"{out}: 23 verified image conversions, 11 simulator references, no device access")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--inputs", type=Path, default=ROOT / "tools/out")
    parser.add_argument("archive", type=Path, help="new zip file")
    args = parser.parse_args()
    try:
        with tempfile.TemporaryDirectory() as work:
            pack(args.inputs, args.archive, Path(work))
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))
