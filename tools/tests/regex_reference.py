"""Differential checks for the three regex executors.

Use --backrefs or --dfa with Python's standard re module alone. The full
run also uses the optional google-re2 package. All checks need a C compiler.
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


def pattern(depth, rng):
    alternatives = []
    for _ in range(rng.randint(1, 2)):
        sequence = ""
        for _ in range(rng.randint(0, 3)):
            atom = rng.choice(["a", "b", "[ab]", "[😀b]", "[^a]", ".", "é", "😊", "[a-c]"])
            if depth and rng.random() < 0.30:
                atom = "(" + pattern(depth - 1, rng) + ")"
            sequence += atom + rng.choice(["", "", "?", "+", "*"])
        alternatives.append(sequence)
    return "|".join(alternatives)


def cases():
    rng = random.Random(123)
    for _ in range(3000):
        expr = pattern(2, rng)
        if rng.random() < 0.2:
            expr = "^" + expr
        if rng.random() < 0.15:
            expr += "$"
        yield expr, ["".join(rng.choices("aaabbc😊é😀", k=rng.randrange(8))) for _ in range(15)]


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
    for expr, samples in cases():
        reference = re2.compile(expr.encode())
        for sample in samples:
            text = sample.encode()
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


def dfa(folder):
    # Keep the host generator and the target reader in separate libraries.
    # Only the serialized program crosses their configuration boundary.
    def library(name, code, *sources):
        path = Path(folder) / (name + ".so")
        subprocess.run([
            os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC",
            "-I", ROOT / "src", "-I", ROOT / "tools", "-DREGEX_CONF_ENABLED=1",
            "-DREGEX_CONF_MAX_STATES=255", *sources, ENGINE / "program.c",
            "-x", "c", "-", "-o", path,
        ], check=True, input=code, text=True)
        return ctypes.CDLL(str(path))

    generate = library("generate", r"""
#include "regex_dfa.h"
#include <string.h>
int generate(uint8_t *table, const char *expr, unsigned cap) {
    uint8_t bytes[4096];
    regex_compiler_t compiler;
    regex_program_t program;
    size_t size;
    if (regex_compile(&compiler, &program, bytes, sizeof(bytes),
                      expr, strlen(expr), 0) != REGEX_OK) return -1;
    if (regex_generate_dfa(&program, table, 255, cap, &size)) return 0;
    return (int)size;
}
""", ROOT / "tools/regex_dfa.c", ENGINE / "compile.c").generate
    generate.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint]
    match = library("dfa", r"""
#include <lib/text/regex/regex.h>
int fullmatch(const uint8_t *table, size_t size, const char *text, size_t length) {
    regex_program_t program;
    regex_t m;
    if (regex_open(&program, table, size) != REGEX_OK ||
        regex_init(&m, &program, NULL, 0, 0) != REGEX_OK) return -1;
    regex_status_t s = regex_match(&m, text, length);
    return s == REGEX_MATCH ? 1 : s == REGEX_NO_MATCH ? 0 : -1;
}
""", "-DREGEX_CONF_DFA=1", ENGINE / "execute.c").fullmatch
    match.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
    table = ctypes.create_string_buffer(65535)

    def compare_table(expr, samples, caps=(65535,)):
        reference = re.compile(expr, re.DOTALL)
        count = 0
        for cap in caps:
            size = generate(table, expr.encode(), cap)
            if size == 0 and not count and cap < 65535:
                continue  # The smallest caps may not fit even a fully sparse map.
            if not 0 < size <= cap:
                raise AssertionError((expr, cap, size))
            for sample in samples:
                text = sample.encode()
                actual = match(table, size, text, len(text))
                if actual != int(reference.fullmatch(sample) is not None):
                    raise AssertionError((expr, cap, sample, actual))
                count += 1
        return count

    count = sum(compare_table(expr, samples) for expr, samples in cases())
    # Change the byte cap to move the split between direct and sparse maps.
    caps = (20, 32, 48, 64, 96, 128, 160, 192, 226, 240, 255, 256, 274, 300, 65535)
    samples = list(map(chr, range(260))) + list(
        "\u07ff\u0800\ud7fe\ud7ff\ue000\ue001❤\uffff\U00010000🍀😀🙏🙐🚗🚘\U0010fffe\U0010ffff")
    for expr in (".", "[^-ÿ]", "[^ÿ-Ā]", "[\x7f-ÿ]", "[\x7f-Ā]", "[À-ö❤🙏-🚗]",
                 "[^aÿ🍀]", "[^😀-🙏é]*", "([😀-🙏]|[a-z])+", "(.|a)*", "[\ud7ff-\ue000]",
                 "[^\U0010ffff]+", "(\U0010ffff|😀|.)*", "[\x01-ÿ]"):
        count += compare_table(expr, samples, caps)
    print(f"PASS {count} Python DFA comparisons including scalar boundaries and NUL")


if __name__ == "__main__":
    if sys.argv[1:] not in ([], ["--backrefs"], ["--dfa"]):
        sys.exit("usage: regex_reference.py [--backrefs | --dfa]")
    with tempfile.TemporaryDirectory() as folder:
        if sys.argv[1:] != ["--backrefs"]:
            dfa(folder)
        if sys.argv[1:] != ["--dfa"]:
            bt = build(folder, True)
            backrefs(bt)
        if not sys.argv[1:]:
            compare((build(folder, False), bt))
