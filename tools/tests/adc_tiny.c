/* Plain C, without Arduino, a timer, or a scheduler. The simulator holds
 * ADC3 steady before reset. Request no extra settling time for this probe. */
#include <cpu/avr/adc.h>

static adc_conversion_t sample;
static volatile uint16_t result;

int main(void)
{
  adc_begin(&sample, 3, 0);
  for (;;) {
    uint16_t value;
    if (adc_step(&sample, 0, 0, &value)) {
      result = value;
      __asm__ volatile (".global adc_done\nadc_done:" ::: "memory");
    }
  }
}
