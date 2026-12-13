/* Compile as either C or C++. The standalone checks require no IPC. */
#include <assert.h>
#include <lib/text/records.h>
#ifdef TEST_RECORD_PIPE
#include <lib/text/records_pipe.h>
#endif

static const uint8_t input[] =
    "\r\n\n" "🌍\r\n" "a\rb\n" "\r\r\n" "A\0B\n"
    "12345\r\n" "1234\rX\n" "\xf0\x9f\r\n" "\xc0\x80\n"
    "\xed\xa0\x80\n" "\xf4\x90\x80\x80\n" "👍\n" "ok\r\n";
static const struct {
    utf8_record_status_t status;
    size_t length;
    const char *payload;
} want[] = {
    {UTF8_RECORD_END, 0, ""}, {UTF8_RECORD_END, 0, ""},
    {UTF8_RECORD_END, 4, "🌍"}, {UTF8_RECORD_END, 3, "a\rb"},
    {UTF8_RECORD_END, 1, "\r"}, {UTF8_RECORD_END, 3, "A\0B"},
    {UTF8_RECORD_LIMIT, 0, NULL}, {UTF8_RECORD_LIMIT, 0, NULL},
    {UTF8_RECORD_INVALID, 0, NULL}, {UTF8_RECORD_INVALID, 0, NULL},
    {UTF8_RECORD_INVALID, 0, NULL}, {UTF8_RECORD_INVALID, 0, NULL},
    {UTF8_RECORD_END, 4, "👍"}, {UTF8_RECORD_END, 2, "ok"}
};

static void check(utf8_record_status_t status, utf8_record_t *r,
                  const uint8_t *out, size_t *index)
{
    if (status == UTF8_RECORD_MORE) return;
    size_t i = (*index)++;
    assert(i < sizeof(want) / sizeof(*want) && status == want[i].status);
    if (status == UTF8_RECORD_END) {
        assert(r->length == want[i].length);
        if (out) assert(!memcmp(out, want[i].payload, r->length));
    }
}

static void spans(size_t chunk, int copy)
{
    utf8_record_t r;
    utf8_record_reset(&r);
    size_t pos = 0, index = 0;
    uint8_t buf[5] = {0, 0, 0, 0, 0xaa};
    uint8_t *out = copy ? buf : NULL;
    while (pos < sizeof(input) - 1) {
        size_t used, n = sizeof(input) - 1 - pos;
        if (n > chunk) n = chunk;
        utf8_record_status_t status = utf8_record_feed(&r, input + pos, n, &used, out, 4);
        assert(used && used <= n && buf[4] == 0xaa);
        if (status == UTF8_RECORD_MORE) assert(used == n);
        check(status, &r, out, &index);
        pos += used;
    }
    assert(index == sizeof(want) / sizeof(*want));
}

#ifdef TEST_RECORD_PIPE
static void ring(size_t size, size_t start, size_t budget)
{
    ipc_pipe_t in;
    uint8_t storage[11], out[4];
    utf8_record_t r;
    utf8_record_reset(&r);
    assert(ipc_pipe_init(&in, storage, size, NULL, NULL) == ERR_SUCCESS);
    in.head = in.tail = start;
    assert(utf8_record_read(&r, &in, budget, out, 4) == UTF8_RECORD_MORE);
    size_t pos = 0, index = 0;
    while (pos < sizeof(input) - 1 || ipc_pipe_available(&in)) {
        pos += ipc_pipe_write(&in, input + pos, sizeof(input) - 1 - pos);
        size_t before = ipc_pipe_available(&in);
        assert(utf8_record_read(&r, &in, 0, out, 4) == UTF8_RECORD_MORE);
        assert(before == ipc_pipe_available(&in));
        utf8_record_status_t status = utf8_record_read(&r, &in, budget, out, 4);
        size_t used = before - ipc_pipe_available(&in);
        assert(used && used <= budget && used <= before);
        check(status, &r, out, &index);
    }
    assert(index == sizeof(want) / sizeof(*want));
}
#endif

static void compare_byte(utf8_feed_t *d, utf8_validator_t *v, uint8_t b)
{
    assert(utf8_feed_byte(d, b) == utf8_validate_byte(v, b));
    assert(d->need == v->need);
}

static void validator(void)
{
    /* Every possible lead and first continuation, then every possible
     * later byte in a four-byte scalar. Check recovery after errors too. */
    for (unsigned first = 0; first < 256; ++first) {
        for (unsigned next = 0; next < 256; ++next) {
            utf8_feed_t d;
            utf8_validator_t v;
            d.need = v.need = 0;
            compare_byte(&d, &v, (uint8_t)first);
            compare_byte(&d, &v, (uint8_t)next);
            compare_byte(&d, &v, 'a');
        }
    }
    for (unsigned pos = 2; pos <= 3; ++pos) {
        for (unsigned b = 0; b < 256; ++b) {
            utf8_feed_t d;
            utf8_validator_t v;
            d.need = v.need = 0;
            compare_byte(&d, &v, 0xf0);
            compare_byte(&d, &v, 0x90);
            if (pos == 3) compare_byte(&d, &v, 0x80);
            compare_byte(&d, &v, (uint8_t)b);
        }
    }
}

int main(void)
{
    validator();
    for (size_t n = 1; n <= sizeof(input); ++n) {
        spans(n, 0);
        spans(n, 1);
    }
    utf8_record_t r;
    utf8_record_reset(&r);
    size_t used;
    uint8_t partial[] = {0xf0, 0x9f, '\r'};
    assert(utf8_record_feed(&r, NULL, 0, &used, NULL, 4) == UTF8_RECORD_MORE && !used);
    assert(utf8_record_feed(&r, partial, 3, &used, NULL, 4) == UTF8_RECORD_MORE && used == 3);
    memset(partial, 0, sizeof(partial));
    utf8_record_reset(&r);
    const uint8_t empty[] = "X\n\r\n";
    assert(utf8_record_feed(&r, empty, 4, &used, NULL, 0) == UTF8_RECORD_LIMIT && used == 2);
    assert(utf8_record_feed(&r, empty + 2, 2, &used, NULL, 0) == UTF8_RECORD_END && !r.length);
    uint8_t long_line[259];
    memset(long_line, 'a', 256);
    memcpy(long_line + 256, "\r\n\n", 3);
    assert(utf8_record_feed(&r, long_line, sizeof(long_line), &used, NULL, 256) == UTF8_RECORD_END);
    assert(used == 258 && r.length == 256);
    assert(utf8_record_feed(&r, long_line, sizeof(long_line), &used, NULL, 255) == UTF8_RECORD_LIMIT);
    assert(used == 258);
    assert(utf8_record_feed(&r, long_line + used, 1, &used, NULL, 255) == UTF8_RECORD_END);
    assert(!r.length && used == 1);

    /* A custom ASCII delimiter leaves LF and CR alone. A consumer that
     * yields on a saved CR must see it again before the next byte. */
    const uint8_t text[] = "\r\n:ok";
    text_record_part_t p = text_record_peek(text, sizeof(text) - 1, ':', NULL);
    assert(p.kind == TEXT_RECORD_DATA && p.data == text && p.length == 2);
    p = text_record_peek(text + 2, 3, ':', NULL);
    assert(p.kind == TEXT_RECORD_END);
    uint8_t cr = '\r';
    assert(text_record_peek(NULL, 0, ':', NULL).length == 0);
    assert(text_record_peek(NULL, 0, '\n', &cr).length == 0);
    p = text_record_peek(text + 2, 3, '\n', &cr);
    assert(p.kind == TEXT_RECORD_SAVED_CR && *p.data == '\r');
    assert(!text_record_advance(p, 0, &cr) && cr);
    assert(!text_record_advance(p, 1, &cr) && !cr);

#ifdef TEST_RECORD_PIPE
    for (size_t size = 2; size <= 11; ++size)
        for (size_t start = 0; start < size; ++start)
            for (size_t budget = 1; budget <= size; ++budget)
                ring(size, start, budget);
#endif
    return 0;
}
