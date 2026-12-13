#ifndef PROTODUINO_LIB_INPUT_BUTTON_H
#define PROTODUINO_LIB_INPUT_BUTTON_H

#include <stdbool.h>
#include <stdint.h>
#include "../math/time_units.h"

/* One logical level per sample. Zero-initialized state starts released.
 * Use the same units for timestamps and intervals. Check a running timer
 * before 65536 units have elapsed from its start. */
enum {
  BUTTON_NONE,
  BUTTON_PRESS,
  BUTTON_RELEASE,
  BUTTON_HOLD,
  BUTTON_REPEAT
};

typedef struct {
  uint16_t since;
  uint8_t pressed : 1;
  uint8_t pending : 1;
} button_t;

/* Keep the low 16 bits for the button's short debounce intervals. */
static inline uint16_t button_ms_from_us(uint64_t us)
{
  return time_ms16_from_us64(us);
}

static inline uint8_t button_step(button_t *s, bool down, uint16_t now, uint16_t debounce)
{
  if (down == s->pressed) {
    s->pending = 0;
    return BUTTON_NONE;
  }
  /* A binary input has only one possible candidate opposite the stable
   * level. A return to the stable level cancels its entire interval. */
  if (debounce) {
    if (!s->pending) {
      s->pending = 1;
      s->since = now;
      return BUTTON_NONE;
    }
    if ((uint16_t)(now - s->since) < debounce)
      return BUTTON_NONE;
  }
  s->pending = 0;
  s->pressed = down;
  return down ? BUTTON_PRESS : BUTTON_RELEASE;
}

/* Optional timing from the confirmed press. A bouncing release can
 * change key.since without restarting the hold timer. */
typedef struct {
  button_t key;
  uint16_t last;
  bool held;
} button_timed_t;

static inline uint8_t button_timed_step(button_timed_t *s, bool down, uint16_t now,
                                        uint16_t debounce, uint16_t hold, uint16_t repeat)
{
  uint8_t edge = button_step(&s->key, down, now, debounce);
  if (edge == BUTTON_PRESS) {
    s->last = now;
    s->held = false;
  }
  if (edge || !down || !s->key.pressed)
    return edge;

  bool first = hold && !s->held;
  uint16_t wait = first ? hold : repeat;
  if (!wait || (uint16_t)(now - s->last) < wait)
    return BUTTON_NONE;

  /* Coalesce overdue repeats. A late sample never starts a catch-up loop. */
  s->last = now;
  s->held = true;
  return first ? BUTTON_HOLD : BUTTON_REPEAT;
}

#endif
