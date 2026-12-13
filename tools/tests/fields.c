#include <assert.h>
#include <lib/text/nmea.h>
static void check(field_format_t format, const char *input, const char *expected, field_result_t status)
{
  size_t len = strlen(input);
  for (size_t split = 0; split <= len; ++split) {
    uint8_t output[12];
    field_reader_t r;
    field_begin(&r, format, "x", 1, output, sizeof(output));
    field_feed(&r, (const uint8_t *)input, split);
    field_feed(&r, (const uint8_t *)input + split, len - split);
    assert(field_finish(&r) == status);
    if (expected) assert(r.length == strlen(expected) && !memcmp(output, expected, r.length));
  }
}
static uint32_t now;
static nmea_result_t sentence(nmea_t *n, const char *s)
{
  nmea_result_t rc = NMEA_MORE;
  while (*s) {
    nmea_result_t got = nmea_byte(n, (uint8_t)*s++, now += 2084);
    if (got != NMEA_MORE) rc = got;
  }
  return rc;
}
int main(void)
{
#if FIELD_CONF_KV
  check(FIELD_KV, "a=b&x=hi\\&a\\=🙂&k=7", "hi&a=🙂", FIELD_OK);
  check(FIELD_KV, "x=bad\\", NULL, FIELD_INVALID);
  check(FIELD_KV, "x=a&k", NULL, FIELD_INVALID);
#endif
#if FIELD_CONF_CSV
  check(FIELD_CSV, "n,\"c,\"\"ø🙂\"\"\",b", "c,\"ø🙂\"", FIELD_OK);
  check(FIELD_CSV, "n,,", "", FIELD_OK);
  check(FIELD_CSV, "n,\"x\ny\",b", "x\ny", FIELD_OK);
  check(FIELD_CSV, "n,\"open", NULL, FIELD_INVALID);
  check(FIELD_CSV, "n,\"close\"x", NULL, FIELD_INVALID);
  check(FIELD_CSV, "n,", "", FIELD_OK);
  check(FIELD_CSV, "n", NULL, FIELD_MISSING);
  check(FIELD_CSV, "n,0123456789012", NULL, FIELD_LIMIT);
  check(FIELD_CSV, "n,x,\xc0\x80", NULL, FIELD_INVALID);
#endif
#if FIELD_CONF_JSON
  check(FIELD_JSON, "{\"\\u0078\":\"a\\n\\ud83d\\ude42ø\"}", "a\n🙂ø", FIELD_OK);
  check(FIELD_JSON, "{\"x\":true,\"x\":null}", "true", FIELD_OK);
  check(FIELD_JSON, "{\"x\":-1.42e+02}", "-1.42e+02", FIELD_OK);
  check(FIELD_JSON, "{\"x\":\"\\uD800a\"}", NULL, FIELD_INVALID);
  check(FIELD_JSON, "{\"x\":\"\\uDC00\"}", NULL, FIELD_INVALID);
  check(FIELD_JSON, "{\"x\":\"\\q\"}", NULL, FIELD_INVALID);
  check(FIELD_JSON, "{\"x\":01}", NULL, FIELD_INVALID);
  check(FIELD_JSON, "{\"x\":4e}", NULL, FIELD_INVALID);
  check(FIELD_JSON, "{\"x\":false,}", NULL, FIELD_INVALID);
  check(FIELD_JSON, "{\"x\":2} x", NULL, FIELD_INVALID);
  check(FIELD_JSON, "{\"x\":2]", NULL, FIELD_INVALID);
  check(FIELD_JSON, "{\"x\":2", NULL, FIELD_INVALID);
  check(FIELD_JSON, "{\"x\":\"\xed\xa0\x80\"}", NULL, FIELD_INVALID);
  check(FIELD_JSON, "{\"x\":[{\"x\":\"界\"},null]}", FIELD_CONF_DEPTH >= 3 ? "界" : NULL,
        FIELD_CONF_DEPTH >= 3 ? FIELD_OK : FIELD_LIMIT);
  check(FIELD_JSON, "[[[[[1]]]]]", NULL, FIELD_LIMIT);
#endif
  int32_t result = 0;
  assert(field_i32((const uint8_t *)"-2147483648", 11, &result) && result == INT32_MIN);
  assert(field_i32((const uint8_t *)"2147483647", 10, &result) && result == INT32_MAX);
  assert(!field_i32((const uint8_t *)"2147483648", 10, &result) && result == INT32_MAX);
  assert(!field_i32((const uint8_t *)"-2147483649", 11, &result));
  assert(!field_i32((const uint8_t *)"1x", 2, &result));
  uint8_t output[12];
#if FIELD_CONF_JSON
  const char *json = "{\"温度\":42}";
  field_reader_t r;
  field_begin(&r, FIELD_JSON, "温度", 0, output, sizeof(output));
  while (*json) field_feed(&r, (const uint8_t *)json++, 1);
  assert(field_finish(&r) == FIELD_OK && r.length == 2 && !memcmp(output, "42", 2));
#endif
  nmea_t n;
  nmea_begin(&n, 2, output, sizeof(output));
  now = UINT32_MAX - 10000;
  const char *gga = "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n";
  assert(sentence(&n, gga) == NMEA_OK && n.length == 8 && !memcmp(output,"4807.038",8));
  assert(sentence(&n, "$GPGGA,123,456*00\r\n") == NMEA_CHECKSUM);
  assert(sentence(&n, "$X,1,abcdefghijklmn") == NMEA_LIMIT);
  assert(sentence(&n, "$X,1,1*Z1\r\n") == NMEA_INVALID);
  assert(sentence(&n, "$X,1,") == NMEA_MORE);
#if NMEA_CONF_GAP_US
  now += NMEA_CONF_GAP_US;
  assert(sentence(&n, "2") == NMEA_TIMEOUT);
#endif
  assert(sentence(&n, gga) == NMEA_OK);
  return 0;
}
