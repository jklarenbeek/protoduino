// Share one AVR ADC between cooperative processes. Use the same
// zero-initialized bus for each participant on the chip.
#ifndef PROTODUINO_SYS_ADC_H
#define PROTODUINO_SYS_ADC_H

#include <cpu/avr/adc.h>
#include <sys/process.h>
#include <sys/clock.h>

typedef struct {
  struct process *owner;
  adc_conversion_t conversion;
} adc_bus_t;

static inline void adc_bus_cancel(adc_bus_t *bus, struct process *p)
{
  if (bus && bus->owner == p) {
    adc_cancel(&bus->conversion);
    bus->owner = NULL;
  }
}

/* Called from PROCESS_WAIT_UNTIL. Only the owner touches the converter.
 * A paused owner can restart its sample when it resumes. A poll keeps
 * the clock running while the ADC is active, without consuming queue slots. */
static inline bool adc_bus_read(adc_bus_t *bus, struct process *p,
                                uint8_t admux, uint32_t settle_us, uint16_t *value)
{
  if (bus->owner && (bus->owner->state == PROCESS_STATE_PAUSED ||
                     (bus->owner == p && ADMUX != admux)))
    adc_bus_cancel(bus, bus->owner);
  if (!bus->owner) {
    bus->owner = p;
    adc_begin(&bus->conversion, admux, clock_time());
  } else if (bus->owner == p && adc_step(&bus->conversion, clock_time(), settle_us, value)) {
    bus->owner = NULL;
    return true;
  }
  process_poll(p);
  return false;
}

#endif
