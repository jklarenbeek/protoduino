/* Count edges over one simulated bounce sequence, including clock wrap. */
#include <lib/input/button.h>
#include "button_wave.h"

static volatile uint8_t result;
#if BUTTON_TEST_RAW
static bool previous;
#else
static button_t key;
#endif

int main(void)
{
  for (uint8_t ms = 0; ms < 64; ++ms) {
    bool down = button_down_at(ms);
#if BUTTON_TEST_RAW
    if (previous != down) ++result;
    previous = down;
#else
    if (button_step(&key, down, (uint16_t)(65520u + ms), 10)) ++result;
#endif
  }
  __asm__ volatile (".global button_done\nbutton_done:\n\tnop" ::: "memory");
  for (;;) {}
}
