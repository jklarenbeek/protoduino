#ifndef PROTODUINO_LIB_INPUT_QUADRATURE_H
#define PROTODUINO_LIB_INPUT_QUADRATURE_H

#include <stdint.h>

/* Supply both phases in the low two bits of a single sample. */
typedef struct {
  int8_t partial;
  uint8_t previous : 2;
  uint8_t missed : 1;
} quadrature_t;

static inline void quadrature_init(quadrature_t *s, uint8_t ab)
{
  s->previous = ab & 3u;
  s->partial = 0;
  s->missed = 0;
}

/* +1 for 00 01 11 10 00, -1 for the reverse, zero between full cycles.
 * Retracing a step cancels it. A two-bit jump loses direction, so start
 * again from the observed phase and leave missed set for the caller. */
static inline int8_t quadrature_step(quadrature_t *s, uint8_t ab)
{
  ab &= 3u;
  uint8_t old = s->previous;
  if (old == ab)
    return 0;
  s->previous = ab;
  if ((old ^ ab) == 3) {
    s->partial = 0;
    s->missed = 1;
    return 0;
  }
  int8_t direction = ((old >> 1) ^ (ab & 1u)) ? 1 : -1;
  s->partial += direction;
  if (s->partial != 4 && s->partial != -4)
    return 0;
  s->partial = 0;
  return direction;
}

#endif
