#ifndef PROTODUINO_TEXT_FIELDS_H
#define PROTODUINO_TEXT_FIELDS_H
#include "utf8_feed.h"
#include <stddef.h>
#include <string.h>

/* Select one field per reader. Input spans are discarded immediately.
 * Only FIELD_OK from field_finish commits out[0..length). No trailing NUL. */
#ifndef FIELD_CONF_JSON
#define FIELD_CONF_JSON 1
#endif
#ifndef FIELD_CONF_KV
#define FIELD_CONF_KV 1
#endif
#ifndef FIELD_CONF_CSV
#define FIELD_CONF_CSV 1
#endif
#ifndef FIELD_CONF_DEPTH
#define FIELD_CONF_DEPTH 4
#endif
#if FIELD_CONF_JSON && (FIELD_CONF_DEPTH < 1 || FIELD_CONF_DEPTH > 254)
#error "Use 1..254 JSON container levels"
#endif
typedef enum { FIELD_KV, FIELD_CSV, FIELD_JSON } field_format_t;
typedef enum { FIELD_OK, FIELD_MISSING, FIELD_INVALID, FIELD_LIMIT } field_result_t;
typedef struct {
  const char *key;
  uint8_t *out;
  size_t capacity, length, matched;
  utf8_validator_t utf8;
  uint8_t format, state, result;
  bool selected, found, mismatch, escape;
#if FIELD_CONF_JSON
  uint8_t stack[FIELD_CONF_DEPTH], depth, token, digits, number;
  uint16_t code, high;
#endif
} field_reader_t;

static inline void field_begin(field_reader_t *r, field_format_t format, const char *key,
                               size_t column, uint8_t *out, size_t capacity)
{
  memset(r, 0, sizeof(*r));
  r->format = (uint8_t)format;
  r->key = key;
  r->out = out;
  r->capacity = capacity;
  if ((!out && capacity) || (format != FIELD_CSV && !key)) r->result = FIELD_INVALID;
  if (format == FIELD_CSV) {
    r->matched = column;
    r->selected = !column;
  }
}

static inline void field_emit(field_reader_t *r, uint8_t c, bool key)
{
  if (key) {
    if (!r->mismatch) {
      if (!r->key[r->matched] || (uint8_t)r->key[r->matched] != c) r->mismatch = true;
      else ++r->matched;
    }
  } else if (r->selected) {
    if (r->length == r->capacity) r->result = FIELD_LIMIT;
    else r->out[r->length++] = c;
  }
}

static inline void field_select(field_reader_t *r)
{
  r->selected = !r->found && !r->mismatch && !r->key[r->matched];
  r->mismatch = false;
  r->matched = 0;
}
static inline void field_end_value(field_reader_t *r)
{
  if (r->selected) r->found = true;
  r->selected = false;
}

#if FIELD_CONF_KV
static inline void field_kv_byte(field_reader_t *r, uint8_t c)
{
  if (r->escape) r->escape = false;
  else if (c == '\\') { r->escape = true; return; }
  else if (!r->state && c == '=') { field_select(r); r->state = 1; return; }
  else if (c == '&') {
    if (!r->state) r->result = FIELD_INVALID;
    field_end_value(r);
    r->state = 0;
    return;
  }
  field_emit(r, c, !r->state);
}
#endif

#if FIELD_CONF_CSV
static inline void field_csv_byte(field_reader_t *r, uint8_t c)
{
  /* 0 empty, 1 unquoted, 2 quoted, 3 after closing quote */
  if (r->state != 2 && c == ',') {
    field_end_value(r);
    r->selected = r->matched && !--r->matched;
    r->state = 0;
    return;
  }
  if (c == '"') {
    if (!r->state) { r->state = 2; return; }
    if (r->state == 2) { r->state = 3; return; }
    if (r->state != 3) { r->result = FIELD_INVALID; return; }
    r->state = 2;
  } else if (r->state == 3 || (r->state != 2 && (c == '\r' || c == '\n'))) {
    r->result = FIELD_INVALID;
    return;
  } else if (!r->state) r->state = 1;
  field_emit(r, c, false);
}
#endif

static inline uint8_t field_hex(uint8_t c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return 255;
}

#if FIELD_CONF_JSON
#include "fields_json.h"
#endif

static inline void field_feed(field_reader_t *r, const uint8_t *data, size_t n)
{
  while (n-- && !r->result) {
    uint8_t c = *data++;
    if (utf8_validate_byte(&r->utf8, c) == UTF8_RET_CORRUPT) {
      r->result = FIELD_INVALID;
      return;
    }
    switch (r->format) {
#if FIELD_CONF_CSV
      case FIELD_CSV: field_csv_byte(r, c); break;
#endif
#if FIELD_CONF_KV
      case FIELD_KV: field_kv_byte(r, c); break;
#endif
#if FIELD_CONF_JSON
      case FIELD_JSON: field_json_byte(r, c); break;
#endif
      default: r->result = FIELD_INVALID;
    }
  }
}

static inline field_result_t field_finish(field_reader_t *r)
{
  if (r->result) return (field_result_t)r->result;
  if (r->utf8.need || r->escape) return FIELD_INVALID;
  switch (r->format) {
#if FIELD_CONF_CSV
    case FIELD_CSV: if (r->state == 2) return FIELD_INVALID; break;
#endif
#if FIELD_CONF_KV
    case FIELD_KV: if (!r->state) return FIELD_INVALID; break;
#endif
#if FIELD_CONF_JSON
    case FIELD_JSON:
      field_json_byte(r, ' ');
      if (r->result || r->depth || r->state != FJ_DONE || r->token) return FIELD_INVALID;
      break;
#endif
    default: return FIELD_INVALID;
  }
  return r->found || r->selected ? FIELD_OK : FIELD_MISSING;
}

static inline bool field_i32(const uint8_t *s, size_t n, int32_t *value)
{
  if (!n || !value || !s) return false;
  bool neg = *s == '-';
  if (neg) { ++s; if (!--n) return false; }
  uint32_t v = 0;
  while (n--) {
    uint8_t d = (uint8_t)(*s++ - '0');
    if (d > 9 || v > 214748364UL || (v == 214748364UL && d > 7 + neg)) return false;
    v = v * 10 + d;
  }
  *value = neg ? (v == 2147483648UL ? INT32_MIN : -(int32_t)v) : (int32_t)v;
  return true;
}
#endif
