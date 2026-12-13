/* Same 64-sample trace as the scheduled benchmark, without the scheduler. */
#include <stdint.h>
#ifndef PI_BENCH_ENABLED
#define PI_BENCH_ENABLED 1
#endif
#if PI_BENCH_ENABLED
#include <lib/math/pi_control.h>
static const pi_config_t config = {128, 32, 128, 0, 200, true};
static pi_state_t state;
#else
#include <mod/curve.h>
static const curve_t curve = {128, 228, 0, 200};
#endif

static const uint8_t levels[] = {160, 160, 255, 128, 124, 96, 0, 128};
static volatile uint16_t result;

int main(void)
{
  uint16_t trace = 0;
  for (uint8_t i = 0; i < 64; ++i) {
    uint8_t sample = levels[i >> 3];
#if PI_BENCH_ENABLED
    uint8_t dt = i ? ((i - 1) % 4 + 1) * 2 : 0;
    uint8_t command = pi_step(&state, &config, sample, dt);
#else
    uint8_t command = curve_map(&curve, sample);
#endif
    trace = (uint16_t)(trace * 31u + command);
  }
  result = trace;
  __asm__ volatile (".global pi_done\npi_done:\n\tnop" ::: "memory");
  for (;;) {}
}
