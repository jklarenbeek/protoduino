"""Syntax-check the TUI guide's layout examples with the AVR sketch compiler."""
from pathlib import Path
import re
import subprocess


ROOT = Path(__file__).resolve().parents[2]


def check_snippet(snippet, line):
    code = f'#line {line} "docs/tui.md"\n{snippet}'
    if snippet.startswith("TUI("):
        code = ("static tui_context_t tui; static tui_scrollbuf_t scroll;\n"
                "void render() { TUI_CTX(&tui) {\n" + code + "} }\n")
    if not snippet.startswith("#include"):
        code = "#include <protoduino.h>\n#include <lib/tui/tui.h>\n" + code
    subprocess.run(["avr-g++", "-std=gnu++11", "-mmcu=atmega2560", "-DF_CPU=16000000",
                    "-include", "tools/core/core.h", "-Isrc", "-Isrc/sys", "-fpermissive",
                    "-w", "-fsyntax-only", "-x", "c++", "-"], cwd=ROOT,
                   input=code.encode("utf-8"), check=True)


def test_layout_examples():
    guide = (ROOT / "docs/tui.md").read_text(encoding="utf-8")
    checked = 0
    for match in re.finditer(r"^```c\n(.*?)^```", guide, re.S | re.M):
        if "TUI(TUI_ID(" in match[1]:
            check_snippet(match[1], guide.count("\n", 0, match.start(1)) + 1)
            checked += 1
    if checked < 8:
        raise AssertionError(f"Only {checked} TUI examples found")
    print(f"PASS {checked} TUI layout examples")


if __name__ == "__main__":
    test_layout_examples()
