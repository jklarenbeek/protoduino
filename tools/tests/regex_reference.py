"""Differential checks for both executors and for backreferences.

Use --backrefs for Python's standard re module alone. The shared dialect
also uses the optional google-re2 package. Both checks need a C compiler.
"""
import ctypes
import os
from pathlib import Path
import random
import re
import subprocess
import sys
import tempfile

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


def check(probe, expr, text, search, expected):
    offsets = (ctypes.c_uint32 * 34)()
    n = probe(expr.encode(), text, search, offsets)
    actual = tuple(tuple(-1 if v == 0xffffffff else v for v in offsets[i:i+2])
                   for i in range(0, 2*n, 2))
    if n < 0 or actual != expected:
        raise AssertionError((expr, text, search, n, actual, expected))


def compare(probes):
    import re2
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
                expected = tuple(match.span(i) for i in range(reference.groups + 1)) if match else ()
                for probe in probes:
                    check(probe, expr, text, search, expected)
                count += 1
    print(f"PASS {count} RE2 comparisons per executor including capture offsets")


def backrefs(probe):
    rng = random.Random(456)
    count = 0
    for atom in (".", "[aé😀]", "[ab]+", "a?", "a|ab|é|😀", "[^:]*"):
        for form in (r"(@)\1", r"(@):\1", r"(@)?\1", r"(@)\1*",
                     r"(@)(.)\2\1", r"((@)\2)\1", r"(?:(@)b|a)\1", r"(@)+\1"):
            expr = form.replace("@", atom)
            reference = re.compile(expr)
            for _ in range(100):
                a = "".join(rng.choices("aaabbé😀", k=rng.randrange(5)))
                text = rng.choice((a + a, a + ":" + a, a, "😀" + a + a + "é", a + "ab"))
                for search in (False, True):
                    match = (reference.search if search else reference.fullmatch)(text)
                    # Python strings use scalar indices. Protoduino exposes byte offsets.
                    expected = tuple(tuple(-1 if i < 0 else len(text[:i].encode()) for i in span)
                                     for span in match.regs) if match else ()
                    check(probe, expr, text.encode(), search, expected)
                    count += 1
    print(f"PASS {count} Python backreference comparisons including capture offsets")


def build(folder, backtrack):
    library = Path(folder) / ("backtrack.so" if backtrack else "nfa.so")
    # Allow enough work to resolve ambiguous expressions for comparison.
    # The C limits suite separately exercises exhaustion with tiny budgets.
    flags = ["-DREGEX_CONF_BACKTRACK=1", "-DREGEX_CONF_BACKTRACK_FRAMES=256",
             "-DREGEX_CONF_BACKTRACK_STEPS=4000000"] if backtrack else []
    subprocess.run([
        os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC",
        "-I", ROOT / "src", "-DREGEX_CONF_ENABLED=1", "-DREGEX_CONF_CAPTURES=16",
        *flags, "-x", "c", "-", ENGINE / "compile.c", ENGINE / "program.c",
        ENGINE / "execute.c", ENGINE / "backtrack.c", "-o", library,
    ], check=True, input=PROBE, text=True)
    probe = ctypes.CDLL(str(library)).probe
    probe.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int,
                      ctypes.POINTER(ctypes.c_uint32)]
    return probe


if __name__ == "__main__":
    if sys.argv[1:] not in ([], ["--backrefs"]):
        sys.exit("usage: regex_reference.py [--backrefs]")
    with tempfile.TemporaryDirectory() as folder:
        bt = build(folder, True)
        backrefs(bt)
        if not sys.argv[1:]:
            compare((build(folder, False), bt))
