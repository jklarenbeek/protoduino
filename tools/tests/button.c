/* Plain C and C++. No Arduino headers, clock, scheduler or pipes. */
#include <assert.h>
#include <string.h>
#include <lib/input/button.h>
#include <lib/input/quadrature.h>

static void timestamps(void)
{
  const uint64_t ends[] = {1000, 65536000, UINT64_C(1) << 32,
                           UINT64_C(1000) << 32, UINT64_C(1) << 48, UINT64_MAX};
  for (unsigned i = 0; i < sizeof(ends) / sizeof(*ends); ++i) {
    for (unsigned offset = 0; offset < 2048; ++offset) {
      uint64_t us = ends[i] + offset - 1024;
      assert(time_ms32_from_us64(us) == (uint32_t)(us / 1000));
      assert(button_ms_from_us(us) == (uint16_t)(us / 1000));
    }
  }
}

static void edges(void)
{
  /* At unit spacing the reference is a run of delay + 1 equal samples.
   * Exercise every ten-sample history, with the clock wrapping halfway. */
  for (unsigned delay = 0; delay <= 5; ++delay) {
    for (unsigned bits = 0; bits < 1024; ++bits) {
      button_t key;
      memset(&key, 0, sizeof(key));
      bool pressed = false;
      unsigned count = 0;
      for (unsigned i = 0; i < 10; ++i) {
        bool down = (bits >> i) & 1;
        count = down == pressed ? 0 : count + 1;
        uint8_t expected = BUTTON_NONE;
        if (count > delay) {
          pressed = down;
          count = 0;
          expected = down ? BUTTON_PRESS : BUTTON_RELEASE;
        }
        assert(button_step(&key, down, (uint16_t)(65531 + i), delay) == expected);
        assert(key.pressed == pressed);
      }
    }
  }
  static button_t key;
  assert(button_step(&key, true, 60000, 40000) == BUTTON_NONE);
  assert(button_step(&key, true, 60000, 40000) == BUTTON_NONE);
  assert(button_step(&key, true, 34463, 40000) == BUTTON_NONE);
  assert(button_step(&key, true, 34464, 40000) == BUTTON_PRESS);
  assert(button_step(&key, false, 34465, 5) == BUTTON_NONE);
  assert(button_step(&key, true, 35500, 5) == BUTTON_NONE);
  assert(key.pressed && !key.pending);
}

static void timing(void)
{
  static button_timed_t key, repeat, hold;
  assert(button_timed_step(&key, true, 65530, 2, 5, 3) == BUTTON_NONE);
  assert(button_timed_step(&key, true, 65532, 2, 5, 3) == BUTTON_PRESS);
  assert(button_timed_step(&key, true, 0, 2, 5, 3) == BUTTON_NONE);
  assert(button_timed_step(&key, false, 1, 2, 5, 3) == BUTTON_NONE);
  assert(button_timed_step(&key, true, 2, 2, 5, 3) == BUTTON_HOLD);
  assert(button_timed_step(&key, true, 4, 2, 5, 3) == BUTTON_NONE);
  assert(button_timed_step(&key, true, 5, 2, 5, 3) == BUTTON_REPEAT);
  assert(button_timed_step(&key, true, 99, 2, 5, 3) == BUTTON_REPEAT);
  assert(button_timed_step(&key, true, 99, 2, 5, 3) == BUTTON_NONE);
  assert(button_timed_step(&key, false, 102, 2, 5, 3) == BUTTON_NONE);
  assert(button_timed_step(&key, false, 104, 2, 5, 3) == BUTTON_RELEASE);
  assert(button_timed_step(&key, true, 105, 2, 5, 3) == BUTTON_NONE);
  assert(button_timed_step(&key, true, 107, 2, 5, 3) == BUTTON_PRESS);
  assert(button_timed_step(&key, true, 112, 2, 5, 3) == BUTTON_HOLD);

  assert(button_timed_step(&repeat, true, 1, 0, 0, 3) == BUTTON_PRESS);
  assert(button_timed_step(&hold, true, 1, 0, 3, 0) == BUTTON_PRESS);
  assert(button_timed_step(&repeat, true, 4, 0, 0, 3) == BUTTON_REPEAT);
  assert(button_timed_step(&hold, true, 4, 0, 3, 0) == BUTTON_HOLD);
  assert(button_timed_step(&repeat, true, 7, 0, 0, 3) == BUTTON_REPEAT);
  assert(button_timed_step(&hold, true, 7, 0, 3, 0) == BUTTON_NONE);
}

static void encoder(void)
{
  const uint8_t phase[] = {0, 1, 3, 2};
  quadrature_t q;
  for (int start = 0; start < 4; ++start) {
    for (int dir = -1; dir <= 1; dir += 2) {
      quadrature_init(&q, phase[start]);
      for (int i = 1; i <= 8; ++i) {
        uint8_t ab = phase[(start + dir * i + 8) % 4];
        assert(quadrature_step(&q, ab | 0xfc) == (i % 4 ? 0 : dir));
        assert(!quadrature_step(&q, ab) && !q.missed);
      }
    }
  }
  quadrature_init(&q, 0);
  assert(!quadrature_step(&q, 1) && !quadrature_step(&q, 0));
  assert(!q.partial && !q.missed);
  assert(!quadrature_step(&q, 1) && !quadrature_step(&q, 2));
  assert(!q.partial && q.missed);
  assert(!quadrature_step(&q, 0) && !quadrature_step(&q, 1));
  assert(!quadrature_step(&q, 3) && quadrature_step(&q, 2) == 1);
  assert(q.missed);
  quadrature_init(&q, 2);
  assert(!q.missed);
}

int main(void)
{
  timestamps();
  edges();
  timing();
  encoder();
  return 0;
}
