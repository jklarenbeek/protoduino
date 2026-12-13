#ifndef PROTODUINO_LIB_MATH_PI_CONTROL_H
#define PROTODUINO_LIB_MATH_PI_CONTROL_H

#include <stdbool.h>
#include <stdint.h>

/* Byte measurements and commands. Positive error raises the output.
 * Set reverse for cooling, where higher measurements need more output. */
typedef struct {
  uint8_t setpoint;
  uint8_t kp_q4;    /* proportional gain in sixteenths */
  uint8_t ki_q16;   /* integral gain in 1/65536 per millisecond */
  uint8_t low, high;
  bool reverse;
} pi_config_t;

/* Zero initialization starts at the lower output limit. */
typedef struct {
  int32_t integral_q16;
} pi_state_t;

static inline void pi_reset(pi_state_t *s, uint8_t bias)
{
  s->integral_q16 = (int32_t)bias << 16;
}

static inline int32_t pi_clamp(int32_t value, int32_t low, int32_t high)
{
  return value < low ? low : value > high ? high : value;
}

/* Pass zero on the first sample. After a gap over 32767 ms, update
 * proportional control but skip the integral for the stale interval.
 * One step takes constant work, regardless of the number of missed ticks. */
static inline uint8_t pi_step(pi_state_t *s, const pi_config_t *c,
                              uint8_t sample, uint32_t elapsed_ms)
{
  if (c->high < c->low) {
    pi_reset(s, 0);
    return 0;
  }
  int16_t error = (int16_t)c->setpoint - sample;
  if (c->reverse) error = -error;
  int32_t lo = (int32_t)c->low << 16;
  int32_t hi = (int32_t)c->high << 16;
  int32_t bias = pi_clamp(s->integral_q16, lo, hi);
  int32_t p = (int32_t)error * c->kp_q4 * 4096;
  int32_t base = pi_clamp(bias + p, lo, hi);

  /* Cast before multiplying on 16-bit AVR. The largest positive sum is
   * 255*65536 + 255*255*32767 = 2147385855, below INT32_MAX. */
  int32_t delta = 0;
  if (elapsed_ms <= 32767u)
    delta = (int32_t)error * c->ki_q16 * (uint16_t)elapsed_ms;
  int32_t out = pi_clamp(base + delta, lo, hi);

  /* Both terms act in the same direction. Keep only the increment
   * that fit between the proportional command and its output limit. */
  s->integral_q16 = bias + (out - base);
  return (uint8_t)(out >> 16);
}

#endif
