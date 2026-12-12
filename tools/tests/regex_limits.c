/* Deliberately tiny ceilings. Separate validation, frame and operation
 * exhaustion and require the same outcome with one-unit scheduler turns. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <lib/text/regex/regex.h>

static regex_compiler_t compiler;
static regex_program_t program;
static REGEX_WORKSPACE(work, REGEX_CONF_MAX_STATES);
static regex_t m;
static uint8_t bytes[128];

static void setup(const char *pat)
{
    assert(regex_compile(&compiler, &program, bytes, sizeof(bytes), pat, strlen(pat),
                         REGEX_CAPTURE) == REGEX_OK);
    assert(regex_init(&m, &program, work, sizeof(work), 0) == REGEX_OK);
}

static void check(const char *text, regex_status_t want, size_t consumed)
{
    size_t n = strlen(text);
    assert(regex_match(&m, text, n) == want);
    regex_reset(&m);
    size_t off = 0;
    regex_status_t s = REGEX_YIELD;
    for (unsigned i = 0; i < 32 && s == REGEX_YIELD; ++i) {
        uint16_t budget = 1;
        if (off < n) {
            size_t used;
            s = regex_feed(&m, text + off, n - off, &used, &budget);
            assert(used <= 1);
            off += used;
        } else {
            s = regex_finish(&m, &budget);
        }
    }
    assert(off == consumed && s == want);
    uint16_t budget = 100;
    assert(regex_finish(&m, &budget) == want && budget == 100);
    regex_span_t span;
    assert(regex_span(&m, 0, &span) == (want == REGEX_MATCH));
}

int main(void)
{
    setup("........");
    check("12345678", REGEX_MATCH, 8);
    check("123456789", REGEX_LIMIT, 8);
    check("1234567\xff" "9", REGEX_INVALID_UTF8, 8);
    check("12345678", REGEX_MATCH, 8);

    setup("a?b?c?");
    check("abc", REGEX_LIMIT, 3); /* three pending alternatives */
    setup("a?b?");
    check("ab", REGEX_MATCH, 2);
    regex_thread_t one[1];
    assert(regex_init(&m, &program, one, sizeof(one), 0) == REGEX_OK);
    check("ab", REGEX_LIMIT, 2); /* caller supplied just one frame */

    /* Matching eight bytes would take 21 units including the four
     * reference bytes. Extra finish calls cannot refill the 20-unit cap. */
    setup("(....)\\1");
    check("abcdabcd", REGEX_LIMIT, 8);
    check("abcdXbcd", REGEX_NO_MATCH, 8);
    setup("(...)\\1");
    check("abcabc", REGEX_MATCH, 6);
    check("abcdab", REGEX_NO_MATCH, 6);
    puts("PASS regex record, frame and step limits");
}
