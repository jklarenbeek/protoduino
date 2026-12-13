/* One byte per call, no scheduler or record buffer. */
#include <lib/text/records.h>

static utf8_record_t reader;
static volatile uint8_t result;

int main(void)
{
    static const uint8_t input[] = "12345\r\n🌍\r\n";
    for (uint8_t i = 0; i < sizeof(input) - 1; ++i) {
        size_t used;
        utf8_record_status_t s = utf8_record_feed(&reader, input + i, 1, &used, NULL, 4);
        if (used != 1) break;
        if (i == 6 && s == UTF8_RECORD_LIMIT) result = 1;
        else if (i == 12 && s == UTF8_RECORD_END && reader.length == 4 && result == 1)
            result = 2;
        else if (s != UTF8_RECORD_MORE) break;
    }
    __asm__ volatile (".global records_done\nrecords_done:\n\tnop" ::: "memory");
    for (;;) {}
}
