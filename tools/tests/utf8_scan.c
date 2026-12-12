/* Differential checks against decoding each rune or feeding each byte. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <lib/text/utf8_feed.h>

static bool valid(const char *s, uint16_t len)
{
    utf8_feed_t decoder = {0};
    for (uint16_t i = 0; i < len; ++i)
        if (utf8_feed_byte(&decoder, (uint8_t)s[i]) == UTF8_RET_CORRUPT) return false;
    return decoder.need == 0;
}

static void check(const char *s, uint16_t len)
{
    uint16_t prefix = 0;
    while (prefix < len && (uint8_t)s[prefix] < 128) ++prefix;
    assert(utf8_ascii_prefix(s, len) == prefix);
    assert(utf8_validn(s, len) == valid(s, len));
    assert(utf8_valid(s) == valid(s, strlen(s)));
    int count = 0;
    for (const char *p = s; *p; ++count) {
        rune16_t r16;
        rune32_t r32;
        uint8_t n = utf8_torune16(&r16, p);
        assert(n && n == utf8_torune32(&r32, p));
        p += n;
    }
    assert(utf8_strlen(s) == count);
    assert(utf8_strlen32(s) == count);
}

static void boundaries(void)
{
    /* Exact-size allocations make a speculative read beyond a short span
       visible under AddressSanitizer, including misaligned inputs. */
    for (int n = 1; n <= 64; ++n) {
        char *p = malloc(n);
        assert(p);
        memset(p, 'x', n);
        for (int i = 0; i < n; ++i) {
            assert(utf8_ascii_prefix(p + i, n - i) == n - i);
            assert(utf8_validn(p + i, n - i));
        }
        const char tail[] = "\xf0\x90\x80";
        for (int i = 1; i <= n && i <= 3; ++i) {
            memcpy(p + n - i, tail, i);
            assert(!utf8_validn(p, n));
            assert(utf8_ascii_prefix(p, n) == n - i);
        }
        p[n - 1] = 0;
        check(p, n);
        free(p);
    }
    char *large = calloc(UINT16_MAX, 1);
    assert(large);
    assert(utf8_ascii_prefix(large, UINT16_MAX) == UINT16_MAX);
    assert(utf8_validn(large, UINT16_MAX));
    free(large);
}

static void search(void)
{
    const char emoji[] = "😀";
    const char replacement[] = "\xef\xbf\xbd";
    const char surrogate[] = "\xed\xa0\x80";
    const char broken[] = "\xff";
    const char malformed[] = "\xffx";
    assert(utf8_valid(replacement));
    assert(utf8_strrchr(emoji, UTF8_DECODE_ERROR) == emoji);
    assert(!utf8_strrchr32(replacement, UTF8_DECODE_ERROR32));
    assert(utf8_strrchr32(surrogate, UTF8_DECODE_ERROR32) == surrogate);
    assert(utf8_strstr(broken, "😀x") == NULL);
    assert(utf8_strstr32(broken, "\xed\xa0\x80x") == NULL);
    assert(utf8_strstr(malformed, "😀x") == malformed);
    assert(utf8_strstr32(malformed, "\xed\xa0\x80x") == malformed);
    assert(!utf8_strstr32(malformed, "�x"));
    assert(utf8_strstr(emoji, "\xff") == emoji);
    assert(utf8_strchr32(emoji, 0) == emoji + 4);
    assert(utf8_strrchr(emoji, 0) == emoji + 4);
    assert(utf8_strchr(malformed, 'x') == malformed + 1);
    assert(utf8_strrchr32(malformed, 'x') == malformed + 1);
}

int main(void)
{
    boundaries();
    search();
    char s[65];
    for (unsigned i = 0; i <= 0xffff; ++i) {
        s[0] = (char)(i >> 8);
        s[1] = (char)i;
        s[2] = s[3] = (char)0x80;
        s[4] = 0;
        check(s, 4);
        s[2] = 0;
        check(s, 2);
    }
    uint32_t state = 17;
    for (unsigned i = 0; i < 50000; ++i) {
        unsigned n = i % sizeof(s);
        for (unsigned j = 0; j < n; ++j) {
            state = state * 1664525u + 1013904223u;
            s[j] = (char)(state >> 24);
        }
        s[n] = 0;
        check(s, n);
    }
    puts("PASS UTF-8 length, strict validation, prefix and search");
}
