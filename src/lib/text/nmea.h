#ifndef PROTODUINO_TEXT_NMEA_H
#define PROTODUINO_TEXT_NMEA_H
#include "fields.h"

/* Checksum-bearing $ sentences. Column zero is the sentence identifier.
 * A new '$' always resynchronizes. Output is valid only on NMEA_OK. */
#ifndef NMEA_CONF_BYTES
#define NMEA_CONF_BYTES 82
#endif
#if NMEA_CONF_BYTES < 7 || NMEA_CONF_BYTES > 255
#error "Choose a sentence limit between 7 and 255 bytes"
#endif
#ifndef NMEA_CONF_GAP_US
#define NMEA_CONF_GAP_US 100000UL
#endif
typedef enum {
  NMEA_MORE, NMEA_OK, NMEA_MISSING, NMEA_CHECKSUM, NMEA_INVALID, NMEA_TIMEOUT, NMEA_LIMIT
} nmea_result_t;
typedef struct {
  uint8_t *out;
  uint8_t capacity, length, select, column, phase, count, sum, received;
#if NMEA_CONF_GAP_US
  uint32_t last;
#endif
} nmea_t;

static inline void nmea_begin(nmea_t *s, uint8_t column, uint8_t *out, uint8_t capacity)
{
  memset(s, 0, sizeof(*s));
  s->out = out;
  s->capacity = out ? capacity : 0;
  s->select = column;
}

static inline nmea_result_t nmea_byte(nmea_t *s, uint8_t c, uint32_t now)
{
  uint8_t phase = s->phase;
  s->phase = 0;
#if NMEA_CONF_GAP_US
  uint32_t elapsed = now - s->last;
  s->last = now;
#else
  (void)now;
#endif
  if (c == '$') {
    s->sum = s->length = s->column = 0;
    s->phase = s->count = 1;
    return NMEA_MORE;
  }
  if (!phase) return NMEA_MORE;
#if NMEA_CONF_GAP_US
  if (elapsed >= NMEA_CONF_GAP_US) return NMEA_TIMEOUT;
#endif
  if (s->count == NMEA_CONF_BYTES) return NMEA_LIMIT;
  ++s->count;
  if (phase == 1) {
    if (c == '*') {
      if (s->count < 3) return NMEA_INVALID;
      phase = 2;
    } else {
      if (c < 32 || c > 126) return NMEA_INVALID;
      s->sum ^= c;
      if (c == ',') ++s->column;
      else if (s->column == s->select) {
        if (s->length == s->capacity) return NMEA_LIMIT;
        s->out[s->length++] = c;
      }
    }
  } else if (phase <= 3) {
    uint8_t d = field_hex(c);
    if (d > 15) return NMEA_INVALID;
    if (phase == 2) s->received = d << 4;
    else s->received |= d;
    ++phase;
  } else if (phase == 4) {
    if (c != '\r') return NMEA_INVALID;
    phase = 5;
  } else {
    if (c != '\n') return NMEA_INVALID;
    if (s->sum != s->received) return NMEA_CHECKSUM;
    return s->column < s->select ? NMEA_MISSING : NMEA_OK;
  }
  s->phase = phase;
  return NMEA_MORE;
}
#endif
