/*
 * Connect a potentiometer between the board's ADC reference voltage
 * and ground. Connect its wiper to A0 on an Uno or Mega, GP26 on a Pico.
 *
 *   sense | limit | blink     toggle at a high or low threshold
 *   vcc   | serial:0          report supply voltage at 115200 baud
 *
 * The first reading sets the initial state. Turn past the upper third
 * and back below the lower third to see the LED change. The two AVR
 * sources share one ADC. Other processes get turns while it settles.
 * The Pico uses its existing short hardware conversion.
 */
#if defined(__AVR__) && !defined(ADC_CONF_ASYNC)
#define ADC_CONF_ASYNC 1
#endif
#define VCC_CONF_MILLIS 256
#include <protoduino.h>
#include <sys/process/serial.h>
#include <mod/sense.h>
#include <mod/limit.h>
#include <mod/blink.h>
#include <mod/vcc.h>

PROCESS_INSTANCE(sense, knob);
PROCESS_INSTANCE(limit, threshold);
PROCESS_INSTANCE(blink, led);
PROCESS_INSTANCE(vcc, supply);
#if defined(__AVR__) && ADC_CONF_ASYNC
static adc_bus_t converter;
#endif
static bool connected;

void setup()
{
  process_init(NULL);
  process_new(&process_type_serial_process0, &serial_process0_proc);
  serial_process0_proc.baud = 115200;
  process_new(&process_type_sense, &knob);
  process_new(&process_type_limit, &threshold);
  process_new(&process_type_blink, &led);
  process_new(&process_type_vcc, &supply);
#if defined(__AVR__) && ADC_CONF_ASYNC
  knob.adc = supply.adc = &converter;
#endif
  sense_pin(&knob.sense, 0);
  threshold.limit.on = 170;
  threshold.limit.off = 85;
  tick_start();
}

void loop()
{
  process_run();
  tick_run();
  if (!connected)
    connected = process_connect(&knob.base, &threshold.base) &&
                process_connect(&threshold.base, &led.base) &&
                process_connect(&supply.base, &serial_process0_proc.base);
}
