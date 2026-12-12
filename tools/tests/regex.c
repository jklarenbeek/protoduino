/* Whole and chunked inputs, using the public API only. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <lib/text/regex/regex.h>
#include "temperature.h"
#include "repeated.h"

static regex_compiler_t compiler;
static regex_program_t program;
static uint8_t bytes[4096];
static REGEX_WORKSPACE(work, REGEX_CONF_MAX_STATES);
static regex_t m;

static regex_status_t compile(const char *pat)
{
    return regex_compile(&compiler, &program, bytes, sizeof(bytes), pat, strlen(pat), 0);
}

#if REGEX_CONF_STREAM
static regex_status_t chunk(const char *text, size_t len, uint16_t slice)
{
    size_t count = 0;
    for (;;) {
        uint16_t budget = slice;
        size_t used;
        regex_status_t s = regex_feed(&m, text, len, &used, &budget);
        assert(used <= len);
        len -= used;
        text += used;
        assert(++count < 500000);
        if (s != REGEX_YIELD) {
            assert(s != REGEX_NEED_INPUT || !len);
            return s;
        }
        assert(!budget);
    }
}
#endif

static void check(const char *text, size_t len, regex_status_t want)
{
    assert(regex_match(&m, text, len) == want);
#if REGEX_CONF_STREAM
    for (size_t split = 0; split <= len; ++split) {
        regex_reset(&m);
        size_t used = 1;
        uint16_t zero = 0;
        assert(regex_feed(&m, text, len, &used, &zero) == REGEX_YIELD && !used);
        regex_status_t s = chunk(text, split, 1);
        if (s == REGEX_NEED_INPUT) s = chunk(text + split, len - split, 2);
        unsigned steps = 0;
        while (s == REGEX_NEED_INPUT || s == REGEX_YIELD) {
            uint16_t budget = 1;
            s = regex_finish(&m, &budget);
            assert(++steps < 2000);
        }
        assert(s == want);
    }
#endif
}

static void test(const char *pattern, const char *text, uint8_t flags, regex_status_t want)
{
    assert(compile(pattern) == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), flags) == REGEX_OK);
    check(text, strlen(text), want);
}

#if REGEX_CONF_BACKREF && REGEX_CONF_REPEAT && REGEX_CONF_CLASSES && REGEX_CONF_ALTERNATION
static regex_status_t capture(const char *pat)
{
    return regex_compile(&compiler, &program, bytes, sizeof(bytes),
                         pat, strlen(pat), REGEX_CAPTURE);
}

static void references(void)
{
    const char pattern[] = "^([^:]+):\\1$";
    assert(capture(pattern) == REGEX_OK);
    assert(program.size == sizeof(repeated) && !memcmp(bytes, repeated, sizeof(repeated)));
    assert(regex_open_P(&program, repeated) == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    regex_span_t span;
    check("温度:温度", sizeof("温度:温度") - 1, REGEX_MATCH);
    assert(regex_span(&m, 1, &span) && span.begin == 0 && span.end == 6);
    check("温度:湿度", sizeof("温度:湿度") - 1, REGEX_NO_MATCH);
    assert(!regex_span(&m, 1, &span));
    check("😀:😀", sizeof("😀:😀") - 1, REGEX_MATCH);
    check("a\0:a\0", 5, REGEX_MATCH);
    check("a\0:a", 4, REGEX_NO_MATCH);
    check("a:a\xff", 4, REGEX_INVALID_UTF8);
    check("a:a\xf0\x9f", 5, REGEX_INVALID_UTF8);

    /* A failed greedy branch must rewind both its position and its tags. */
    assert(capture("(a+)\\1") == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    check("aaaa", 4, REGEX_MATCH);
    assert(regex_span(&m, 1, &span) && span.begin == 0 && span.end == 2);
    check("aaa", 3, REGEX_NO_MATCH);
    assert(capture("(a|ab)\\1") == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    check("abab", 4, REGEX_MATCH);
    assert(capture("(?:(a)b|a)\\1") == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    check("aa", 2, REGEX_NO_MATCH); /* group 1 never participated */
    assert(capture("()\\1*") == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    check("", 0, REGEX_MATCH);
    check("x", 1, REGEX_NO_MATCH);
    assert(capture("(a?)+\\1") == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    check("a", 1, REGEX_MATCH);
    assert(regex_span(&m, 1, &span) && span.begin == 1 && span.end == 1);
#if REGEX_CONF_SEARCH
    assert(capture("(.)\\1") == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), REGEX_SEARCH) == REGEX_OK);
    check("🔥éé!", sizeof("🔥éé!") - 1, REGEX_MATCH);
    assert(regex_span(&m, 0, &span) && span.begin == 4 && span.end == 8);
    assert(regex_span(&m, 1, &span) && span.begin == 4 && span.end == 6);
    check("xx\xff", 3, REGEX_INVALID_UTF8);
#endif
#if REGEX_CONF_IGNORECASE
    assert(capture("(.)\\1") == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), REGEX_ICASE) == REGEX_OK);
    check("Aa", 2, REGEX_MATCH);
#if PROTODUINO_UNICODE_LEVEL > 0
    check("Éé", sizeof("Éé") - 1, REGEX_MATCH);
#endif
#endif
#if REGEX_CONF_CAPTURES >= 2
    assert(capture("((.)\\2)\\1") == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    check("xxxx", 4, REGEX_MATCH);
    check("xxyy", 4, REGEX_NO_MATCH);
#endif
#if REGEX_CONF_CAPTURES >= 10
    assert(capture("()()()()()()()()()(x)\\10") == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    check("xx", 2, REGEX_MATCH);
#endif
    assert(capture("\\1(a)") == REGEX_SYNTAX && compiler.error_offset == 0);
    assert(capture("(a\\1)") == REGEX_SYNTAX && compiler.error_offset == 2);
    assert(capture("(a)\\2") == REGEX_SYNTAX && compiler.error_offset == 3);
    assert(capture("(a)\\1234567890") == REGEX_SYNTAX);
    assert(capture("[\\1]") == REGEX_UNSUPPORTED);
    assert(capture("(a)\\0") == REGEX_UNSUPPORTED);
    assert(capture("(a)\\1") == REGEX_OK);
    const size_t n = program.size;
    /* The penultimate instruction in this program is the reference. */
    bytes[n - 8] = 0;
    assert(regex_open(&program, bytes, n) == REGEX_BAD_PROGRAM);
    bytes[n - 8] = 2;
    assert(regex_open(&program, bytes, n) == REGEX_BAD_PROGRAM);
    bytes[n - 8] = 1;
    bytes[7] = 0; /* a forged feature mask cannot hide the reference */
    assert(regex_open(&program, bytes, n) == REGEX_BAD_PROGRAM);
}
#endif

static void boundaries(void)
{
    const char emoji[] = "😀";
    for (unsigned i = 1; i < 4; ++i) {
        assert(!utf8_validn(emoji, i));
        assert(regex_compile(&compiler, &program, bytes, sizeof(bytes), emoji, i, 0)
               == REGEX_INVALID_UTF8);
    }
    assert(!utf8_validn("a\0\xff", 3));
    assert(utf8_validn("\0\xef\xbf\xbd\xf4\x8f\xbf\xbf", 8));
    test(".", "😀", 0, REGEX_MATCH);
    check("\0", 1, REGEX_MATCH);
    check("\xef\xbf\xbd", 3, REGEX_MATCH);
    check("\xf4\x8f\xbf\xbf", 4, REGEX_MATCH);
    test(".", "e\xcc\x81", 0, REGEX_NO_MATCH);
    test("..", "e\xcc\x81", 0, REGEX_MATCH);
    const char *invalid[] = {"\xc0\x80", "\x80", "\xc2", "\xe0\x9f\xbf",
        "\xed\xa0\x80", "\xf0\x8f\x80\x80", "\xf4\x90\x80\x80", "\xff",
        "\xf0\x9f\x98", "\xf0x", "a\xff"};
    for (size_t i = 0; i < sizeof(invalid)/sizeof(*invalid); ++i) {
        check(invalid[i], strlen(invalid[i]), REGEX_INVALID_UTF8);
        assert(compile(invalid[i]) == REGEX_INVALID_UTF8);
    }
    assert(regex_compile(&compiler, &program, bytes, sizeof(bytes), "a\0b", 3, 0) == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    check("a\0b", 3, REGEX_MATCH);
}

int main(void)
{
    boundaries();
#if REGEX_CONF_BACKREF && REGEX_CONF_REPEAT && REGEX_CONF_CLASSES && REGEX_CONF_ALTERNATION
    references();
#elif !REGEX_CONF_BACKREF
    assert(regex_open_P(&program, repeated) == REGEX_UNSUPPORTED);
#if REGEX_CONF_CAPTURES
    assert(regex_compile(&compiler, &program, bytes, sizeof(bytes),
                         "(a)\\1", 5, REGEX_CAPTURE) == REGEX_UNSUPPORTED);
#endif
#endif
#if REGEX_CONF_MAX_STATES == 255
    /* Index 254 is usable. The compiler reserves 255 for an unpatched link. */
    char many[258];
    memset(many, 'a', sizeof(many));
    assert(regex_compile(&compiler, &program, bytes, sizeof(bytes), many, 254, 0) == REGEX_OK);
    assert(program.states == 255);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    assert(regex_match(&m, many, 254) == REGEX_MATCH);
    assert(regex_compile(&compiler, &program, bytes, sizeof(bytes), many, 255, 0) == REGEX_LIMIT);
#if REGEX_CONF_CLASSES
    many[0] = '[';
    many[256] = ']';
    assert(regex_compile(&compiler, &program, bytes, sizeof(bytes), many, 257, 0) == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    check("b", 1, REGEX_NO_MATCH);
    many[256] = 'a';
    many[257] = ']';
    assert(regex_compile(&compiler, &program, bytes, sizeof(bytes), many, 258, 0) == REGEX_LIMIT);
#endif
#endif
    test("", "", 0, REGEX_MATCH);
    test("", "a", 0, REGEX_NO_MATCH);
    test("^你😀$", "你😀", 0, REGEX_MATCH);
    test("\\.\\+\\(\\)\\t", ".+()\t", 0, REGEX_MATCH);
    assert(compile("(?=a)") == REGEX_UNSUPPORTED);
    assert(compile("\\1") == REGEX_UNSUPPORTED);
    assert(compile("a{2}") == REGEX_UNSUPPORTED);
    assert(compile("(") == REGEX_SYNTAX);
    assert(compile(")") == REGEX_SYNTAX);
    assert(compile("abc\\") == REGEX_SYNTAX && compiler.error_offset == 3);
    assert(compile("*a") == REGEX_SYNTAX);
    assert(compile("((((((((((x))))))))))") == REGEX_LIMIT);
    assert(regex_compile(&compiler, &program, bytes, 10, "x", 1, 0) == REGEX_LIMIT);

    assert(compile("abc") == REGEX_OK);
    assert(regex_init(&m, &program, work, 1, 0) == REGEX_LIMIT);
    uint16_t size = program.size;
    assert(regex_open(&program, bytes, size - 1) == REGEX_BAD_PROGRAM);
    bytes[9] = 255; /* invalid branch */
    assert(regex_open(&program, bytes, size) == REGEX_BAD_PROGRAM);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_BAD_PROGRAM);

#if REGEX_CONF_REPEAT && REGEX_CONF_CLASSES
    assert(compile("^T=-?[0-9]+°C$") == REGEX_OK);
    assert(program.size == sizeof(temperature) && !memcmp(bytes, temperature, sizeof(temperature)));
    assert(regex_open_P(&program, temperature) == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
    check("T=-42°C", sizeof("T=-42°C") - 1, REGEX_MATCH);
    test("[a-cxy😀-🙏]+[^0-9-]", "b😀xé", 0, REGEX_MATCH);
    test("[ab][^a-z][x-y]", "aAy", 0, REGEX_MATCH);
    test("[^0-9]+", "a0b", 0, REGEX_NO_MATCH);
    assert(compile("[a-c]") == REGEX_OK);
    bytes[11] = 200; /* invalid range count */
    assert(regex_open(&program, bytes, program.size) == REGEX_BAD_PROGRAM);
    assert(compile("[z-a]") == REGEX_SYNTAX);
    assert(compile("[]") == REGEX_SYNTAX);
    assert(compile("[") == REGEX_SYNTAX);
#else
    assert(regex_open_P(&program, temperature) == REGEX_UNSUPPORTED);
#endif
#if REGEX_CONF_REPEAT && REGEX_CONF_ALTERNATION && REGEX_CONF_CLASSES
    test("^(温度|湿度)=[0-9]+$", "湿度=30", 0, REGEX_MATCH);
#endif
#if REGEX_CONF_REPEAT && REGEX_CONF_ALTERNATION
    test("(ab|a)*b", "aabab", 0, REGEX_MATCH);
    test("((a*)*)*b", "aaab", 0, REGEX_MATCH);
    test("(|x?)*", "xx", 0, REGEX_MATCH);
#if REGEX_CONF_BACKTRACK
    test("(a|aa)*b", "aaaaa", 0, REGEX_NO_MATCH);
    /* A hard limit is a separate outcome from proving there is no match. */
    assert(regex_match(&m, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 34) == REGEX_LIMIT);
#else
    test("(a|aa)*b", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 0, REGEX_NO_MATCH);
#endif
    test("a|ab", "ab", 0, REGEX_MATCH);
    test("a?b+", "bb", 0, REGEX_MATCH);
    assert(compile("a**") == REGEX_SYNTAX);
#endif
#if !REGEX_CONF_ALTERNATION
    assert(compile("a|b") == REGEX_UNSUPPORTED);
#endif
#if !REGEX_CONF_REPEAT
    assert(compile("a+") == REGEX_UNSUPPORTED);
#endif
#if REGEX_CONF_SEARCH
    test("a", "ba\xff", REGEX_SEARCH, REGEX_INVALID_UTF8);
    test("^a", "ba", REGEX_SEARCH, REGEX_NO_MATCH);
    test("a$", "ba", REGEX_SEARCH, REGEX_MATCH);
    test("$", "xy", REGEX_SEARCH, REGEX_MATCH);
#if REGEX_CONF_ALTERNATION
    test("a|ab", "😊ab", REGEX_SEARCH, REGEX_MATCH);
#if REGEX_CONF_SPANS
    regex_span_t span;
    assert(regex_span(&m, 0, &span) && span.begin == 4 && span.end == 5);
    test("ab|a", "😊ab", REGEX_SEARCH, REGEX_MATCH);
    assert(regex_span(&m, 0, &span) && span.begin == 4 && span.end == 6);
#if REGEX_CONF_REPEAT
    test("a.*z|b", "abcz", REGEX_SEARCH, REGEX_MATCH);
    assert(regex_span(&m, 0, &span) && span.begin == 0 && span.end == 4);
    test("(|é+)*", "é", REGEX_SEARCH, REGEX_MATCH);
    assert(regex_span(&m, 0, &span) && span.begin == 0 && span.end == 0);
#endif
#endif
#endif
#endif
#if REGEX_CONF_CAPTURES >= 3 && REGEX_CONF_SEARCH && REGEX_CONF_REPEAT && REGEX_CONF_ALTERNATION
    const char *pat = "(é+)(?:/)(猫|狗)(x)?";
    assert(regex_compile(&compiler, &program, bytes, sizeof(bytes), pat, strlen(pat),
                         REGEX_CAPTURE) == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), REGEX_SEARCH) == REGEX_OK);
    check("🔥éé/猫!", sizeof("🔥éé/猫!") - 1, REGEX_MATCH);
    assert(regex_span(&m, 1, &span) && span.begin == 4 && span.end == 8);
    assert(regex_span(&m, 2, &span) && span.begin == 9 && span.end == 12);
    assert(!regex_span(&m, 3, &span));
#if REGEX_CONF_CAPTURES < 5
    assert(regex_compile(&compiler, &program, bytes, sizeof(bytes), "()()()()()", 10,
                         REGEX_CAPTURE) == REGEX_LIMIT);
#endif
#endif
#if REGEX_CONF_NAMED && REGEX_CONF_REPEAT
    test("\\w+[\\s]\\D\\d", "Hi_2 \t9", 0, REGEX_MATCH);
    test("\\W\\S", "😀a", 0, REGEX_MATCH);
#elif !REGEX_CONF_NAMED
    assert(compile("\\w") == REGEX_UNSUPPORTED);
#endif
#if REGEX_CONF_IGNORECASE
#if REGEX_CONF_CLASSES
    test("[A-Z]b", "aB", REGEX_ICASE, REGEX_MATCH);
#endif
#if PROTODUINO_UNICODE_LEVEL > 0
    test("éΩ", "Éω", REGEX_ICASE, REGEX_MATCH);
#endif
#endif
    puts("PASS regex");
}
