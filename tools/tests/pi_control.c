/* Independent reference uses a floating-point integrator and caps its
 * available headroom before adding an increment. All scales are binary. */
#include <assert.h>
#include <lib/math/pi_control.h>

static double reference(double *bias, const pi_config_t *c, uint8_t x, uint32_t dt)
{
  if (c->high < c->low) {
    *bias = 0;
    return 0;
  }
  if (*bias < c->low) *bias = c->low;
  if (*bias > c->high) *bias = c->high;
  double e = (int)c->setpoint - x;
  if (c->reverse) e = -e;
  double p = e * c->kp_q4 / 16.0;
  double change = dt > 32767 ? 0 : e * c->ki_q16 * dt / 65536.0;
  double predicted = *bias + p;
  if (predicted >= c->high && change >= 0) return c->high;
  if (predicted <= c->low && change <= 0) return c->low;
  if (change > c->high - predicted) change = c->high - predicted;
  if (change < c->low - predicted) change = c->low - predicted;
  *bias += change;
  return *bias + p;
}

static uint32_t seed = 42;
static uint8_t draw(void)
{
  seed = seed * 1664525u + 1013904223u;
  return (uint8_t)(seed >> 24);
}

int main(void)
{
  pi_state_t state = {0};
  const pi_config_t fan = {128, 32, 128, 0, 200, true};
  const uint8_t x[] = {136,136,136,136,136,255,255,128,124,124,124,128};
  const uint16_t ms[] = {0,64,256,512,1024,2048,3072,4096,4608,5120,6144,7168};
  const uint8_t duty[] = {16,17,20,24,32,200,200,16,4,0,0,8};
  for (unsigned i = 0; i < sizeof(x); ++i) {
    uint16_t dt = i ? ms[i] - ms[i - 1] : 0;
    assert(pi_step(&state, &fan, x[i], dt) == duty[i]);
  }

  /* Integrate even fractions too small to affect an individual output. */
  pi_config_t c = {1, 0, 1, 0, 255, false};
  pi_reset(&state, 0);
  for (unsigned i = 1; i < 256; ++i) assert(pi_step(&state, &c, 0, 256) == 0);
  assert(pi_step(&state, &c, 0, 256) == 1);
  assert(pi_step(&state, &c, 0, UINT32_MAX) == 1);

  /* Maximal positive and negative error with near-full initial bias. */
  c.setpoint = c.ki_q16 = 255;
  pi_reset(&state, 254);
  assert(pi_step(&state, &c, 0, 32767) == 255);
  c.reverse = true;
  assert(pi_step(&state, &c, 0, 32767) == 0);
  c.reverse = false;
  assert(pi_step(&state, &c, 0, 32768) == 0);
  c.kp_q4 = 255;
  assert(pi_step(&state, &c, 0, 32767) == 255);
  assert(state.integral_q16 == 0);
  c.low = 23;
  c.high = 21;
  assert(pi_step(&state, &c, 0, 5) == 0);

  double bias = 0;
  for (unsigned i = 0; i < 4096; ++i) {
    c.setpoint = draw();
    c.kp_q4 = draw() & (i % 3 ? 31 : 255);
    c.ki_q16 = draw();
    c.low = draw() & 63;
    c.high = draw() | 192;
    c.reverse = (i & 1) != 0;
    if (i % 4 == 0) {
      bias = draw();
      pi_reset(&state, (uint8_t)bias);
    }
    for (unsigned j = 0; j < 32; ++j) {
      uint8_t sample = draw();
      uint32_t dt = draw();
      if (j % 8 == 0) dt += (uint32_t)draw() << 8;
      double expected = reference(&bias, &c, sample, dt);
      assert(pi_step(&state, &c, sample, dt) == (uint8_t)expected);
      assert(state.integral_q16 == (int32_t)(bias * 65536.0));
    }
  }
  return 0;
}
