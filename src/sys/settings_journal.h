#ifndef PROTODUINO_SETTINGS_JOURNAL_H
#define PROTODUINO_SETTINGS_JOURNAL_H

/* Internal implementation for sys/settings.h. Slot layout in EEPROM:
 * commit | generation | SETTINGS_COUNT payload bytes | CRC-8/CCITT.
 * Never modify the newest valid slot. A write publishes the other slot
 * only when every byte of its new contents has finished programming. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
  SETTINGS_SLOT_BYTES = SETTINGS_COUNT + 3,
  SETTINGS_EEPROM_BYTES = 2 * SETTINGS_SLOT_BYTES,
  SETTINGS_COMMIT = 0xa5
};
#define SETTINGS_NO_SLOT UINT16_MAX
typedef char settings_count_must_fit_byte[SETTINGS_COUNT > 0 && SETTINGS_COUNT <= 255 ? 1 : -1];

static inline uint8_t settings_crc(uint8_t crc, uint8_t byte)
{
  crc ^= byte;
  for (uint8_t bit = 0; bit < 8; ++bit)
    crc = (uint8_t)((crc << 1) ^ ((crc & 0x80) ? 0x07 : 0));
  return crc;
}

static inline bool settings_valid(uint16_t at)
{
  if (settings_storage_read(at) != SETTINGS_COMMIT) return false;
  uint8_t crc = SETTINGS_COUNT;
  for (uint16_t i = 1; i < SETTINGS_SLOT_BYTES - 1; ++i)
    crc = settings_crc(crc, settings_storage_read(at + i));
  return crc == settings_storage_read(at + SETTINGS_SLOT_BYTES - 1);
}

/* Both slots, when valid, are consecutive modulo 256. */
static inline uint16_t settings_active(void)
{
  const uint16_t a = SETTINGS_CONF_AT, b = a + SETTINGS_SLOT_BYTES;
  if (!settings_valid(a)) return settings_valid(b) ? b : SETTINGS_NO_SLOT;
  if (!settings_valid(b)) return a;
  return (uint8_t)(settings_storage_read(b + 1) - settings_storage_read(a + 1)) == 1 ? b : a;
}

static inline uint8_t settings_value(uint16_t slot, uint8_t index)
{
  return slot == SETTINGS_NO_SLOT ? settings_default(index) : settings_storage_read(slot + 2 + index);
}

static inline uint8_t setting(uint8_t index)
{
  return settings_value(settings_active(), index);
}

typedef struct {
  const uint8_t *values;
  uint16_t from, to, next;
  uint8_t generation, crc, index, value;
} settings_writer_t;

/* A sketch declares its settings in one translation unit. The port and
 * the sketch share a writer reservation, including between byte writes. */
static const void *settings_owner;

static inline bool settings_begin(settings_writer_t *w, const uint8_t *values, uint8_t index, uint8_t value)
{
  if (!w || settings_owner || !settings_storage_ready()) return false;
  w->from = settings_active();
  w->to = w->from == SETTINGS_CONF_AT ? SETTINGS_CONF_AT + SETTINGS_SLOT_BYTES : SETTINGS_CONF_AT;
  w->generation = w->from == SETTINGS_NO_SLOT ? 0 : (uint8_t)(settings_storage_read(w->from + 1) + 1);
  w->crc = SETTINGS_COUNT;
  w->values = values;
  w->index = index;
  w->value = value;
  w->next = 0;
  settings_owner = w;
  return true;
}

/* Borrow exactly SETTINGS_COUNT bytes until complete or cancelled. */
static inline bool settings_save(settings_writer_t *w, const uint8_t *values)
{
  return values && settings_begin(w, values, 0, 0);
}

/* Change one byte without allocating a copy of the other settings. */
static inline bool settings_change(settings_writer_t *w, uint8_t index, uint8_t value)
{
  return index < SETTINGS_COUNT && settings_begin(w, NULL, index, value);
}

static inline void settings_cancel(settings_writer_t *w)
{
  if (w && settings_owner == w) {
    w->values = NULL;
    settings_owner = NULL;
  }
}

/* At most one byte update per call. Even after issuing the final commit,
 * wait for the device to become ready before returning success. */
static inline bool settings_step(settings_writer_t *w)
{
  if (!w || settings_owner != w || !settings_storage_ready()) return false;
  uint16_t pos = w->next++;
  if (!pos) {
    if (settings_storage_read(w->to) == SETTINGS_COMMIT)
      settings_storage_update(w->to, 0);
  } else if (pos < SETTINGS_SLOT_BYTES - 1) {
    uint8_t byte = w->generation;
    if (pos >= 2) {
      uint8_t i = (uint8_t)(pos - 2);
      byte = w->values ? w->values[i] :
             i == w->index ? w->value : settings_value(w->from, i);
    }
    w->crc = settings_crc(w->crc, byte);
    settings_storage_update(w->to + pos, byte);
  } else if (pos == SETTINGS_SLOT_BYTES - 1) {
    settings_storage_update(w->to + pos, w->crc);
  } else if (pos == SETTINGS_SLOT_BYTES) {
    settings_storage_update(w->to, SETTINGS_COMMIT);
  } else {
    settings_cancel(w);
    return true;
  }
  return false;
}

#endif
