// file: ./src/mod/vcc.h

#ifndef __MOD_VCC_H__
#define __MOD_VCC_H__

/* vcc: a sensor. Measures the supply voltage of the chip and writes it to
 * its output every period, as text: "5.0V" and a line end.
 *
 *   vcc | serial:0        a battery monitor on the line
 *
 * On an AVR no part and no pin is needed: the ADC measures its own 1.1 V
 * reference against the supply, and the supply follows from the reading:
 *
 *   reading = 1.1 V / Vcc * 1024      Vcc = 1126.4 V / reading
 *
 * - The conversion takes about 100 microseconds; the process waits for it
 *   like for anything else, and everybody else runs meanwhile.
 * - The first conversion after the input is selected is thrown away: the
 *   reference needs to settle.
 * - With ADC_CONF_ASYNC=1 on AVR, give adc the same adc_bus_t as the
 *   other vcc and sense processes. They then take turns on the ADC.
 * - Needs the tick (sys/tick.h).
 */

#include <sys/process.h>
#include <sys/tick.h>
#include <sys/timer.h>

#ifndef VCC_CONF_MILLIS
#define VCC_CONF_MILLIS 2000
#endif

#if defined(CC_ARCH_RP2)
/* RP2040, RP2350: the supply as a Pico board shows it, a third of VSYS on
 * GP29 (ADC input 3), against the 3.3 V reference. A board without that
 * divider reads what is on GP29. */
#include "hardware/adc.h"
#else
#include <cpu/avr/adc.h>
#if ADC_CONF_ASYNC
#include <sys/adc.h>
#ifndef VCC_CONF_SETTLE
#define VCC_CONF_SETTLE 1000
#endif
#endif

#ifndef ADC_SUPPLY_MUX
#error "vcc: no reference channel known for this part"
#endif
#define VCC_ADMUX ADC_SUPPLY_MUX
#endif /* CC_ARCH_RP2 */

#if defined(__AVR__) && ADC_CONF_ASYNC
#define VCC_ADC_FIELDS adc_bus_t *adc;
#else
#define VCC_ADC_FIELDS uint8_t pass;
#endif

PROCESS_DEFINE(vcc, "vcc", 3,
  struct timer period;
  VCC_ADC_FIELDS
  char         text[6];
);
#undef VCC_ADC_FIELDS

PROCESS_THREAD(vcc, ev, data)
{
  process_vcc_t *self = PROCESS_SELF(vcc);
  uint8_t tenths;
#if !defined(CC_ARCH_RP2)
  uint16_t reading;
#endif
  (void)ev;
  (void)data;

  PROCESS_BEGIN();

  timer_set(&self->period, clock_from_millis(VCC_CONF_MILLIS));

  while (1)
  {
    PROCESS_WAIT_EVENT_UNTIL(timer_expired(&self->period));
    timer_reset(&self->period);

#if defined(CC_ARCH_RP2)
    adc_init();
    adc_gpio_init(29);
    adc_select_input(3);
    tenths = (uint8_t)(((uint32_t)adc_read() * 99u + 2048u) / 4096u); /* 3 x 3.3 V x 10, rounded */
#else
#if ADC_CONF_ASYNC
    if (!self->adc) continue;
    PROCESS_WAIT_UNTIL(adc_bus_read(self->adc, pt_process, VCC_ADMUX, VCC_CONF_SETTLE, &reading));
#else
    ADMUX = VCC_ADMUX;
    for (self->pass = 0; self->pass < 2; self->pass++)
    {
      ADCSRA = _BV(ADEN) | _BV(ADSC) | _BV(ADPS2) | _BV(ADPS1) | _BV(ADPS0);
      PROCESS_WAIT_EVENT_UNTIL(!(ADCSRA & _BV(ADSC)));
    }
    reading = ADC;
    ADCSRA = 0; /* the ADC is off between two measurements */
#endif
    tenths = reading ? (uint8_t)(11264u / reading) : 0; /* 1.1 * 1024 * 10 */
#endif

    self->text[0] = (char)('0' + tenths / 10);
    self->text[1] = '.';
    self->text[2] = (char)('0' + tenths % 10);
    self->text[3] = 'V';
    self->text[4] = '\r';
    self->text[5] = '\n';

    if (pt_process->has_pipeout)
      PROCESS_PIPE_WRITE(self->text, sizeof(self->text));
  }

  /* ended, perhaps in the middle of a conversion: the ADC is switched off */
  PT_FINALLY(&pt_process->pt)
#if defined(__AVR__) && ADC_CONF_ASYNC
  adc_bus_cancel(self->adc, pt_process);
#elif !defined(CC_ARCH_RP2)
  ADCSRA = 0;
#endif

  PROCESS_END();
}

#endif /* __MOD_VCC_H__ */
