// One AVR conversion, driven by the caller's microsecond clock.
// The caller owns the ADC until the sample is ready or cancelled.
#ifndef PROTODUINO_AVR_ADC_H
#define PROTODUINO_AVR_ADC_H

#include <avr/io.h>
#include <stdbool.h>
#include <stdint.h>

// Measure the 1.1 V reference against the supply. MUX 14 on a Mega
// selects a differential input. Its internal reference is on MUX 30.
#if defined(__AVR_ATtiny25__) || defined(__AVR_ATtiny45__) || defined(__AVR_ATtiny85__)
#define ADC_SUPPLY_MUX 0x0C
#elif defined(__AVR_ATmega2560__) || defined(__AVR_ATmega1280__)
#define ADC_SUPPLY_MUX (_BV(REFS0) | 0x1E)
#elif defined(__AVR_ATmega328P__) || defined(__AVR_ATmega328__) || defined(__AVR_ATmega168__) || defined(__AVR_ATmega168P__)
#define ADC_SUPPLY_MUX (_BV(REFS0) | 0x0E)
#endif

// Keep the same ADC clock for synchronous and cooperative measurements.
#if F_CPU >= 12800000UL
#define ADC_CLOCK_BITS (_BV(ADPS2) | _BV(ADPS1) | _BV(ADPS0))
#elif F_CPU >= 6400000UL
#define ADC_CLOCK_BITS (_BV(ADPS2) | _BV(ADPS1))
#elif F_CPU >= 3200000UL
#define ADC_CLOCK_BITS (_BV(ADPS2) | _BV(ADPS0))
#else
#define ADC_CLOCK_BITS (_BV(ADPS1) | _BV(ADPS0))
#endif

enum { ADC_IDLE, ADC_SETTLING, ADC_DISCARD, ADC_SAMPLE };

typedef struct {
  uint32_t started;
  uint8_t phase;
} adc_conversion_t;

static inline void adc_begin(adc_conversion_t *s, uint8_t admux, uint32_t now)
{
  ADMUX = admux;
  ADCSRA = _BV(ADEN) | ADC_CLOCK_BITS;
  s->started = now;
  s->phase = ADC_SETTLING;
}

static inline void adc_cancel(adc_conversion_t *s)
{
  if (s->phase != ADC_IDLE) {
    ADCSRA = 0;
    s->phase = ADC_IDLE;
  }
}

/* Advance at most one phase. Leave *value alone until the second
 * conversion finishes. Unsigned subtraction works across clock wrap. */
static inline bool adc_step(adc_conversion_t *s, uint32_t now,
                            uint32_t settle_us, uint16_t *value)
{
  switch (s->phase) {
    case ADC_SETTLING:
      if ((uint32_t)(now - s->started) < settle_us) return false;
      ADCSRA |= _BV(ADSC);
      s->phase = ADC_DISCARD;
      return false;
    case ADC_DISCARD:
      if (ADCSRA & _BV(ADSC)) return false;
      ADCSRA |= _BV(ADSC);
      s->phase = ADC_SAMPLE;
      return false;
    case ADC_SAMPLE:
      if (ADCSRA & _BV(ADSC)) return false;
      *value = ADC;
      adc_cancel(s);
      return true;
    default:
      return false;
  }
}

#endif
