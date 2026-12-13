#ifndef PROTODUINO_LIB_MATH_TIME_UNITS_H
#define PROTODUINO_LIB_MATH_TIME_UNITS_H

#include <stdint.h>

/* Compute floor(us / 1000) in base 65536. Append a digit to the
 * remainder from the previous division. Each partial dividend is
 * below 65536000, so the target needs no 64-bit divide helper. */
static inline uint32_t time_ms_partial(uint32_t upper, uint16_t digit)
{
  return ((upper % 1000u) << 16) | digit;
}

/* A short clock needs only the last quotient digit. */
static inline uint16_t time_ms16_from_us64(uint64_t us)
{
  uint32_t high = (uint32_t)(us >> 32);
  if (!high) return (uint16_t)((uint32_t)us / 1000u);
  uint32_t middle = time_ms_partial(high, (uint16_t)(us >> 16));
  return (uint16_t)(time_ms_partial(middle, (uint16_t)us) / 1000u);
}

/* Keep the low 32 bits even after the low microsecond word wraps. */
static inline uint32_t time_ms32_from_us64(uint64_t us)
{
  uint32_t high = (uint32_t)(us >> 32);
  if (!high) return (uint32_t)us / 1000u;
  uint32_t middle = time_ms_partial(high, (uint16_t)(us >> 16));
  uint32_t low = time_ms_partial(middle, (uint16_t)us);
  return ((middle / 1000u) << 16) | (low / 1000u);
}

#endif
