/* Stop advancing the transaction at CUT. Protosim resets the MCU,
 * clearing the writer state while preserving the EEPROM bytes. */
#define SETTINGS(X) X(a, 11, "first") X(b, 22, "second") X(c, 33, "third")
#define SETTINGS_CONF_RECOVERABLE 1
#define SETTINGS_CONF_AT 32
#include <sys/settings.h>
#include <avr/io.h>

static volatile uint8_t result;
static const uint8_t records[][SETTINGS_COUNT] = {
  {11, 22, 33}, {40, 50, 60}, {1, 2, 3}, {255, 0, 77}
};

int main(void)
{
  if (MCUSR & _BV(BORF)) {
    uint8_t which = PREVIOUS + (CUT > SETTINGS_SLOT_BYTES);
    uint8_t ok = 1;
    for (uint8_t i = 0; i < SETTINGS_COUNT; ++i)
      if (setting(i) != records[which][i]) ok = 0;
    result = ok;
    __asm__ volatile(".global recovered\nrecovered:\n nop" ::: "memory");
  } else {
    static settings_writer_t w;
    for (int i = 1; i <= PREVIOUS; ++i) {
      if (!settings_save(&w, records[i])) return 1;
      while (!settings_step(&w)) {}
    }
    if (!settings_save(&w, records[PREVIOUS + 1])) return 1;
    while (w.next != CUT && !settings_step(&w)) {}
    __asm__ volatile(".global stopped\nstopped:\n nop" ::: "memory");
  }
  for (;;) {}
}
