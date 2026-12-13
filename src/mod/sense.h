// file: ./src/mod/sense.h

#ifndef __MOD_SENSE_H__
#define __MOD_SENSE_H__

/* sense: a source of samples. Measures a voltage every period and writes
 * it to its output as one byte.
 *
 *   sense | smooth | curve | pwm       a pin, turned into a duty cycle
 *   sense | limit                      the supply, turned into "low" and "ok"
 *   sense | record                     the temperature, kept in EEPROM
 *
 * In the modules for signals a byte is a sample, not a character: 0 to 255,
 * and what that means is between the source and whoever reads it.
 *
 * What it measures is set in the instance, after process_new(). Three
 * functions do it for the usual cases:
 *
 *   sense_supply(&p.sense)   the supply voltage, in tenths of a volt: 50 at 5 V.
 *                      Needs no pin and no part: the ADC measures its own
 *                      1.1 V reference against the supply.
 *   sense_chip(&p.sense)     the temperature of the chip, in degrees above -40 C:
 *                      65 at 25 C. Give or take ten: the sensor differs
 *                      from chip to chip, and SENSE_CONF_TEMP_OFFSET is the
 *                      place to correct it.
 *   sense_pin(&p.sense, n)   ADC channel n against the supply: 0 to 255.
 *
 * and each of them sets these, which can also be set by hand:
 *
 *   sense.admux    what is measured, as the ADMUX register takes it
 *   sense.offset   taken off the 10-bit reading
 *   sense.shift    the rest is shifted right by this
 *   sense.inverse  when not 0: the sample is this divided by the reading
 *
 * `period`, beside them in the instance, is the number of ticks between two
 * samples (sys/tick.h).
 *
 * What does not fit a byte is 255.
 *
 * - The measuring itself is sense_read(), a plain function on a sense_t,
 *   for a sketch that has no RAM for a process per stage and calls the
 *   stages itself (examples/6-attiny).
 * - On AVR sense_read() waits for the reference and two conversions.
 *   Set ADC_CONF_ASYNC=1 and assign the process's adc field to a shared
 *   adc_bus_t to let other processes run meanwhile. Needs micros().
 * - The ADC is switched off after every measurement. Left on, it would
 *   cost a sleeping part a quarter of a milliampere.
 * - A source never waits for its reader: with no output connected, or with
 *   a full pipe, nothing is measured.
 * - Needs the tick. No static variables.
 */

#include <sys/process.h>
#include <sys/tick.h>
#if defined(CC_ARCH_RP2)
/* RP2040, RP2350: inputs 0 to 3 on GP26 to GP29, 4 the temperature sensor,
 * 12 bits of the 3.3 V reference, taken as 10 so that offset and shift mean
 * what they mean on an AVR. sense_supply() reads GP29, which carries a
 * third of VSYS on a Pico board; sense_chip() turns the sensor into degrees
 * above -40 C itself (0.706 V at 27 C, -1.721 mV a degree). */
#include "hardware/adc.h"
#include "hardware/gpio.h"

#define SENSE_PIN(n)  (n)
#define SENSE_VCC     0x83
#define SENSE_TEMP    0x84
#define SENSE_SUPPLY_INVERSE 0

#ifndef SENSE_CONF_TEMP_OFFSET
#define SENSE_CONF_TEMP_OFFSET 0
#endif

#else
#include <cpu/avr/adc.h>
#include <util/delay.h>
#if ADC_CONF_ASYNC
#include <sys/adc.h>
#endif

#ifdef ADC_SUPPLY_MUX
#define SENSE_VCC     ADC_SUPPLY_MUX
#else
#define SENSE_VCC     (_BV(REFS0) | _BV(MUX3) | _BV(MUX2) | _BV(MUX1))
#endif

#if defined(__AVR_ATtiny25__) || defined(__AVR_ATtiny45__) || defined(__AVR_ATtiny85__)
#define SENSE_TEMP    (_BV(REFS1) | _BV(MUX3) | _BV(MUX2) | _BV(MUX1) | _BV(MUX0))
#define SENSE_PIN(n)  (n)
#else
#define SENSE_TEMP    (_BV(REFS1) | _BV(REFS0) | _BV(MUX3))
#define SENSE_PIN(n)  (_BV(REFS0) | (n))
#endif

// 1.1 V at 1024 steps, in tenths of a volt: divided by the reading of the
// reference it is the supply
#define SENSE_SUPPLY_INVERSE 11264u

// the reading of the temperature sensor at -40 C, typically
#ifndef SENSE_CONF_TEMP_OFFSET
#define SENSE_CONF_TEMP_OFFSET 235
#endif

// microseconds a reference gets to settle
#ifndef SENSE_CONF_SETTLE
#define SENSE_CONF_SETTLE 1000
#endif

#define SENSE_ADPS ADC_CLOCK_BITS
#endif /* CC_ARCH_RP2 */

typedef struct sense {
  uint8_t  admux;   /* what is measured                  */
  uint16_t offset;  /* taken off the reading             */
  uint8_t  shift;   /* the rest is shifted right by this */
  uint16_t inverse; /* or: this divided by the reading   */
} sense_t;

#if defined(CC_ARCH_RP2)
static uint8_t sense_read(const sense_t *s)
{
  uint16_t x;
  uint8_t input = s->admux & 7;

  adc_init();
  if (input < 4)
    adc_gpio_init(26 + input);
  adc_set_temp_sensor_enabled(input == 4);
  adc_select_input(input);
  x = adc_read() >> 2;
  adc_set_temp_sensor_enabled(false);

  if (s->admux == SENSE_TEMP)
  {
    /* 67 at 27 C; a degree is 1.721 mV, 0.534 steps of 3.3 V / 1024 */
    int32_t t = 67 - (((int32_t)x * 3300 / 1024 - 706) * 1000 / 1721) + (int16_t)s->offset;
    return t < 0 ? 0 : t > 255 ? 255 : (uint8_t)t;
  }
  if (s->admux == SENSE_VCC)
    return (uint8_t)(((uint32_t)x * 99 + 512) / 1024); /* tenths of a volt: 3 x 3.3 V, rounded */
  x = (x > s->offset ? x - s->offset : 0) >> s->shift;
  return x > 255 ? 255 : (uint8_t)x;
}
#else
static inline uint8_t sense_scale(const sense_t *s, uint16_t x)
{
  if (s->inverse)
    x = x ? s->inverse / x : 255;
  else
    x = (x > s->offset ? x - s->offset : 0) >> s->shift;
  return x > 255 ? 255 : (uint8_t)x;
}

static uint8_t sense_read(const sense_t *s)
{
  uint16_t x;
  uint8_t i;

  ADMUX  = s->admux;
  ADCSRA = _BV(ADEN) | SENSE_ADPS;
  _delay_us(SENSE_CONF_SETTLE);
  for (i = 2; i; i--) // the first one is thrown away
  {
    ADCSRA |= _BV(ADSC);
    while (ADCSRA & _BV(ADSC)) { }
  }
  x = ADC;
  ADCSRA = 0;

  return sense_scale(s, x);
}
#endif

static inline void sense_supply(sense_t *s)
{
  s->admux   = SENSE_VCC;
  s->inverse = SENSE_SUPPLY_INVERSE;
}

static inline void sense_chip(sense_t *s)
{
  s->admux   = SENSE_TEMP;
  s->offset  = SENSE_CONF_TEMP_OFFSET;
  s->shift   = 0;
  s->inverse = 0;
}

static inline void sense_pin(sense_t *s, uint8_t channel)
{
  s->admux   = SENSE_PIN(channel);
  s->offset  = 0;
  s->shift   = 2;
  s->inverse = 0;
}

#if defined(__AVR__) && ADC_CONF_ASYNC
#define SENSE_ADC_FIELD adc_bus_t *adc;
#else
#define SENSE_ADC_FIELD
#endif

PROCESS_DEFINE(sense, "sense", 3,
  SENSE_ADC_FIELD
  sense_t sense;   /* what is measured, and how it is scaled */
  uint8_t period;  /* ticks between two samples              */
  uint8_t ticks;   /* ticks until the next one               */
  uint8_t byte;    /* the sample                             */
);
#undef SENSE_ADC_FIELD

PROCESS_THREAD(sense, ev, data)
{
  process_sense_t *self = PROCESS_SELF(sense);
#if defined(__AVR__) && ADC_CONF_ASYNC
  uint16_t raw;
#endif

  PROCESS_BEGIN();

  while (1)
  {
    PROCESS_WAIT_TICKS(self->ticks, self->period ? self->period : 1);

    if (PROCESS_PIPE_SPACE())
    {
#if defined(__AVR__) && ADC_CONF_ASYNC
      if (!self->adc) continue;
      PROCESS_WAIT_UNTIL(!pt_process->has_pipeout ||
                         adc_bus_read(self->adc, pt_process, self->sense.admux, SENSE_CONF_SETTLE, &raw));
      if (!pt_process->has_pipeout) {
        adc_bus_cancel(self->adc, pt_process);
        continue;
      }
      if (!PROCESS_PIPE_SPACE()) continue;
      self->byte = sense_scale(&self->sense, raw);
#else
      self->byte = sense_read(&self->sense);
#endif
      ipc_pipe_write(PROCESS_PIPEOUT(), &self->byte, 1);
    }
  }

  PT_FINALLY(&pt_process->pt)
  {
#if defined(__AVR__) && ADC_CONF_ASYNC
    adc_bus_cancel(self->adc, pt_process);
#elif !defined(CC_ARCH_RP2)
    ADCSRA = 0;
#endif
  }

  PROCESS_END();
}

#endif /* __MOD_SENSE_H__ */
