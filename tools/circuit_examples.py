#!/usr/bin/env python3
"""Check every sketch's companion circuit, or build the selected lessons."""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "tools/out"
CLOCKS = {"atmega328p": 16000000, "atmega2560": 16000000, "attiny85": 8000000}


def recipe(source):
    doc = json.loads(source.with_suffix(".circuit.json").read_bytes())
    spec = doc["lesson"]
    target = spec["target"]
    build = doc["extensions"]["protoduino"]
    builder = build["builder"]
    defines = build.get("defines", [])
    if not isinstance(defines, list) or not all(
            re.fullmatch(r"[A-Z][A-Z0-9_]*=[A-Z0-9_]+", flag) for flag in defines):
        raise ValueError(f"{source}: expected simple NAME=VALUE defines")
    if (doc["$circuit"] != "0.1" or not doc["components"] or not spec["question"]
            or not spec["observe"] or not 1 <= spec["ms"] <= 60000):
        raise ValueError(f"{source}: incomplete circuit lesson")
    if target in CLOCKS:
        if spec["hz"] != CLOCKS[target] or spec.get("soft") and target != "attiny85":
            raise ValueError(f"{source}: unexpected clock or software UART")
    elif target not in ("rp2040", "rp2350"):
        raise ValueError(f"{source}: unknown board")
    flags = ["-D" + option for option in defines]
    # JSON carries board data, never an executable or a shell command.
    if builder == "build_sketch" and target in CLOCKS:
        command = ["bash", "tools/build_sketch.sh", target, str(spec["hz"]), source, *flags]
    elif builder == "build_rp2" and target not in CLOCKS:
        command = ["bash", "tools/build_rp2.sh", target, source, *flags]
    elif (builder == "arduino-cli" and target == "atmega328p" and not flags
          and build["fqbn"] == "arduino:avr:uno"):
        command = None
    else:
        raise ValueError(f"{source}: unsupported build profile")
    return command, OUT / f"{source.stem}-{target}.elf"


def compile_sketch(source, command, elf):
    if command:
        subprocess.run(command, cwd=ROOT, check=True)
    else:
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run(["arduino-cli", "compile", "-b", "arduino:avr:uno", "--library",
                            ROOT, "--build-path", tmp, source.parent], cwd=ROOT, check=True)
            OUT.mkdir(exist_ok=True)
            shutil.copyfile(Path(tmp) / (source.name + ".elf"), elf)
    print(elf.relative_to(ROOT), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", action="store_true", help="compile into tools/out")
    parser.add_argument("sketch", nargs="*", help="sketch folder name, e.g. 35-shared-adc")
    args = parser.parse_args()
    lessons = {}
    for source in sorted((ROOT / "examples").glob("*/*/*.ino")):
        if source.stem in lessons or source.stem != source.parent.name:
            raise ValueError(f"{source}: duplicate or mismatched sketch name")
        lessons[source.stem] = (source, *recipe(source))
    if not lessons:
        raise ValueError("No example sketches found")
    missing = set(args.sketch) - lessons.keys()
    if missing:
        parser.error("unknown sketch " + ", ".join(sorted(missing)))
    print(f"Checked {len(lessons)} circuit lessons", flush=True)
    if args.build:
        for name in args.sketch or lessons:
            compile_sketch(*lessons[name])


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, TypeError, OSError, subprocess.CalledProcessError) as exc:
        sys.exit(str(exc))
