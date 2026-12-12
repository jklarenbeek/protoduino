"""Optional differential test for the shared subset of RE2 and Protoduino.

Requires the google-re2 Python package and a C compiler. Test bytes directly
so capture offsets have the same unit on both sides.
"""
import ctypes
import os
from pathlib import Path
import random
import subprocess
import tempfile

import re2

ROOT = Path(__file__).resolve().parents[2]
ENGINE = ROOT / "src/lib/text/regex"
RNG = random.Random(123)
PROBE = r"""
#include <lib/text/regex/regex.h>
#include <string.h>

int probe(const char *pattern, const char *input, int search, uint32_t *offsets) {
    uint8_t bytes[4096];
    regex_program_t program;
    regex_compiler_t compiler;
    regex_t m;
    REGEX_WORKSPACE(work, REGEX_CONF_MAX_STATES);
    if (regex_compile(&compiler, &program, bytes, sizeof(bytes),
                      pattern, strlen(pattern), REGEX_CAPTURE) != REGEX_OK ||
        regex_init(&m, &program, work, sizeof(work), search ? REGEX_SEARCH : 0) != REGEX_OK)
        return -1;
    regex_status_t status = regex_match(&m, input, strlen(input));
    if (status == REGEX_NO_MATCH) return 0;
    if (status != REGEX_MATCH) return -1;
    for (unsigned i = 0; i <= program.groups; ++i) {
        regex_span_t span;
        bool ok = regex_span(&m, i, &span);
        offsets[2*i] = ok ? span.begin : UINT32_MAX;
        offsets[2*i+1] = ok ? span.end : UINT32_MAX;
    }
    return 1 + program.groups;
}
"""


def pattern(depth):
    alternatives = []
    for _ in range(RNG.randint(1, 2)):
        sequence = ""
        for _ in range(RNG.randint(0, 3)):
            atom = RNG.choice(["a", "b", "[ab]", "[😀b]", "[^a]", ".", "é", "😊", "[a-c]"])
            if depth and RNG.random() < 0.30:
                atom = "(" + pattern(depth - 1) + ")"
            sequence += atom + RNG.choice(["", "", "?", "+", "*"])
        alternatives.append(sequence)
    return "|".join(alternatives)


def compare(probe):
    count = 0
    for _ in range(3000):
        expr = pattern(2)
        if RNG.random() < 0.2:
            expr = "^" + expr
        if RNG.random() < 0.15:
            expr += "$"
        reference = re2.compile(expr.encode())
        for _ in range(15):
            text = "".join(RNG.choices("aaabbc😊é😀", k=RNG.randrange(8))).encode()
            for search in (False, True):
                match = (reference.search if search else reference.fullmatch)(text)
                offsets = (ctypes.c_uint32 * 34)()
                n = probe(expr.encode(), text, search, offsets)
                expected = tuple(match.span(i) for i in range(reference.groups + 1)) if match else ()
                actual = tuple(tuple(-1 if v == 0xffffffff else v for v in offsets[i:i+2])
                               for i in range(0, 2*n, 2))
                if n < 0 or actual != expected:
                    raise AssertionError((expr, text, search, n, actual, expected))
                count += 1
    print(f"PASS {count} RE2 comparisons including capture offsets")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as folder:
        library = Path(folder) / "probe.so"
        subprocess.run([
            os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC",
            "-I", ROOT / "src", "-DREGEX_CONF_ENABLED=1", "-DREGEX_CONF_CAPTURES=16",
            "-x", "c", "-", ENGINE / "compile.c", ENGINE / "program.c",
            ENGINE / "execute.c", "-o", library,
        ], check=True, input=PROBE, text=True)
        probe = ctypes.CDLL(str(library)).probe
        probe.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int,
                          ctypes.POINTER(ctypes.c_uint32)]
        compare(probe)
