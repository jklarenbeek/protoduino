/* Build twice. Thompson emits validated tables, then the DFA-only build
 * reads them. Compare the terminal status and released byte count for
 * every split, including when a yield leaves part of a scalar pending. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <lib/text/regex/regex.h>
#if !REGEX_CONF_DFA
#include "../regex_dfa.h"
static regex_compiler_t compiler;
static uint8_t bytes[4096];
#endif

static FILE *tables;
static uint8_t table[UINT16_MAX];
static regex_t m;
static REGEX_WORKSPACE(work, REGEX_CONF_MAX_STATES);
static unsigned records, splits;

static void prepare(const char *pattern, size_t cap)
{
    regex_program_t program;
    size_t size;
#if REGEX_CONF_DFA
    (void)pattern;
    assert(fread(&size, sizeof(size), 1, tables) == 1 && size <= cap);
    assert(fread(table, 1, size, tables) == size);
    assert(regex_open(&program, table, size) == REGEX_OK);
    assert(regex_init(&m, &program, NULL, 0, REGEX_SEARCH) == REGEX_UNSUPPORTED);
    assert(regex_init(&m, &program, NULL, 0, REGEX_ICASE) == REGEX_UNSUPPORTED);
#else
    assert(regex_compile(&compiler, &program, bytes, sizeof(bytes),
                         pattern, strlen(pattern), 0) == REGEX_OK);
    const char *error = regex_generate_dfa(&program, table, 255, cap, &size);
    if (error) fprintf(stderr, "%s: %s\n", pattern, error);
    assert(!error && size <= cap);
    assert(fwrite(&size, sizeof(size), 1, tables) == 1);
    assert(fwrite(table, 1, size, tables) == size);
#endif
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
}

static void check(const char *text, size_t length)
{
    regex_status_t whole = regex_match(&m, text, length);
    assert(whole == REGEX_MATCH || whole == REGEX_NO_MATCH || whole == REGEX_INVALID_UTF8);
    ++records;
    for (size_t split = 0; split <= length; ++split) {
        ++splits;
        regex_reset(&m);
        size_t used = 42, offset = 0;
        uint16_t budget = 0;
        assert(regex_feed(&m, text, length, &used, &budget) == REGEX_YIELD && !used);
        unsigned steps = 0;
        regex_status_t s = REGEX_NEED_INPUT;
        for (unsigned part = 0; part < 2; ++part) {
            size_t end = part ? length : split;
            while (offset < end) {
                budget = 1;
                s = regex_feed(&m, text + offset, end - offset, &used, &budget);
                assert(++steps < 20000 && !budget && used <= 1);
                offset += used;
                if (s != REGEX_YIELD) break;
            }
            if (s != REGEX_YIELD && s != REGEX_NEED_INPUT) break;
            assert(offset == end);
        }
        /* Switch straight to finish when the last byte used the budget.
         * Do not assume a transition has already run for that byte. */
        while (s == REGEX_YIELD || s == REGEX_NEED_INPUT) {
            budget = 1;
            s = regex_finish(&m, &budget);
            assert(++steps < 20000 && !budget);
        }
        assert(s == whole && (s == REGEX_INVALID_UTF8 || offset == length));
        budget = 23;
        assert(regex_finish(&m, &budget) == whole && budget == 23);
        assert(regex_feed(&m, NULL, 0, &used, &budget) == whole && !used && budget == 23);
        assert(offset < 256);
        putchar(s);
        putchar((int)offset);
    }
}

#if REGEX_CONF_DFA
static void invalid_tables(void)
{
    /* Two columns, one direct entry, two boundaries, two states. */
    uint8_t valid[] = {'R','X',2,2,2,1,2,0, 0, 0,1,1,0, 128,0,0,1, 0,1,0,0, 2};
    regex_program_t p;
    assert(regex_open(&p, valid, sizeof(valid)) == REGEX_OK);
    for (size_t i = 0; i < sizeof(valid); ++i) {
        assert(regex_open(&p, valid, i) == REGEX_BAD_PROGRAM);
        assert(regex_init(&m, &p, NULL, 0, 0) == REGEX_BAD_PROGRAM);
    }
    const uint8_t mutations[][2] = {
        {0,'?'}, {1,'?'}, {2,1}, {3,0}, {4,0}, {5,2}, {6,1}, {7,0x40},
        {8,2}, {9,2}, {12,2}, {13,1}, {14,0xd8}, {15,17}, {16,2},
        {18,0}, {20,2}, {21,4}
    };
    for (unsigned i = 0; i < sizeof(mutations) / sizeof(*mutations); ++i) {
        uint8_t *byte = valid + mutations[i][0], saved = *byte;
        *byte = mutations[i][1];
        assert(regex_open(&p, valid, sizeof(valid)) == REGEX_BAD_PROGRAM);
        *byte = saved;
    }
    assert(regex_open(&p, valid, sizeof(valid)) == REGEX_OK);
    assert(regex_init(&m, &p, NULL, 0, 0) == REGEX_OK);
    m.length = UINT32_MAX - 1;
    size_t used;
    uint16_t budget = 2;
    assert(regex_feed(&m, "a", 1, &used, &budget) == REGEX_LIMIT && !used);
}
#endif

int main(int argc, char **argv)
{
    assert(argc == 2);
    tables = fopen(argv[1], REGEX_CONF_DFA ? "rb" : "wb");
    assert(tables);
#if REGEX_CONF_DFA
    invalid_tables();
#endif
    static const char *patterns[] = {
        "", ".", "..", "^", "$", "^$", "$^", "a^", "$a", "(^a|b$)", "a$|^b",
        "(|a)*", "(a?)*", "((a|b)*)*b", "(^|a)+$", "(a$|b)*", "(a|aa)+b",
        "(?:a|b|é)+", "[^b😀]*", "[a-cé😀]+", "[a-b]|[b-d]", "[😀-🙏]+",
        ".*水.*", "é?", "[\xed\x9f\xbf-\xee\x80\x80]", "\xf4\x8f\xbf\xbf",
        "^(T|X)=-?[0-9]+°C$", "^T=-?[0-9]+°C$", "^T=-?[0-9]+°C$"
    };
    static const char *samples[] = {
        "", "a", "b", "c", "d", "aaab", "abab", "😀", "🙏", "😁a", "水💡",
        "T=-42°C", "T=0°C", "T=bad", "X=1234°C", "\n", "e\xcc\x81",
        "\x7f", "\xc2\x80", "\xed\x9f\xbf", "\xee\x80\x80", "\xf4\x8f\xbf\xbf",
        "a\xff!", "T=1°C\xf4\x90\x80\x80", "no\xed\xa0\x80", "\x80", "\xc0\x80",
        "\xe0\x80\x80", "\xf0\x80\x80\x80", "\xf0", "\xf0\x90", "\xf0\x90\x80"
    };
    static const char *symbols[] = {"a", "b", "é", "水", "😀", "1"};
    unsigned n = sizeof(patterns) / sizeof(*patterns);
    for (unsigned i = 0; i < n; ++i) {
        prepare(patterns[i], i + 1 == n ? 113 : UINT16_MAX);
        for (unsigned j = 0; j < sizeof(samples) / sizeof(*samples); ++j)
            check(samples[j], strlen(samples[j]));
        check("a\0b", 3);
        check("\0", 1);
        for (unsigned j = 0; j < 216; ++j) {
            char sample[13] = {0};
            for (unsigned k = 1; k <= 36; k *= 6) strcat(sample, symbols[(j / k) % 6]);
            check(sample, strlen(sample));
        }
    }
    /* A 253-scalar literal uses every state ID up to 254 once the
     * dead state and accepting state have been added. */
    char literal[254];
    memset(literal, 'a', 253);
    literal[253] = 0;
    prepare(literal, UINT16_MAX);
#if REGEX_CONF_DFA
    assert(m.program.states == 255);
#endif
    check(literal, 253);
    check(literal, 252);

    /* All 255 allowed singleton ranges in one class. The last member
     * needs a sparse boundary index above 255. */
    char ranges[513] = {'['};
    for (unsigned i = 0; i < 255; ++i) {
        unsigned value = 0x100 + 2 * i;
        ranges[2*i + 1] = (char)(0xc0 | (value >> 6));
        ranges[2*i + 2] = (char)(0x80 | (value & 63));
    }
    ranges[511] = ']';
    prepare(ranges, UINT16_MAX);
#if REGEX_CONF_DFA
    assert(m.program.boundaries == 510);
#endif
    check("\xcb\xbc", 2);
    check("\xcb\xbd", 2);
#if REGEX_CONF_DFA
    assert(fgetc(tables) == EOF);
#endif
    assert(!fclose(tables));
    fprintf(stderr, "%u programs, %u records, %u splits\n", n + 2, records, splits);
    return ferror(stdout) ? 1 : 0;
}
