/* 44-settings. Change the Uno or Mega LED pattern over UART0 at 9600.
 * Use tools/port.mjs with "settings", "set on 8" or "set enabled 0".
 * Reserve EEPROM bytes 32..43 for two copies of the three settings. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/process/serial.h>
#include <mod/blink.h>

#define SETTINGS(X) \
  X(on,      10, "LED on time in 10 ms units") \
  X(off,     90, "LED off time in 10 ms units") \
  X(enabled,  1, "zero stops the LED")
#ifndef SETTINGS_CONF_RECOVERABLE
#define SETTINGS_CONF_RECOVERABLE 1
#endif
#ifndef SETTINGS_CONF_AT
#define SETTINGS_CONF_AT 32
#endif
#include <sys/settings.h>

#ifndef PORT_CONF_LEVEL
#define PORT_CONF_LEVEL PORT_LEVEL_SETTINGS
#endif
#include <mod/port.h>

static uint16_t duration[2];
static uint32_t due;
static bool lit, enabled;

void settings_apply(void)
{
  uint16_t slot = settings_active();
  duration[0] = 10u * settings_value(slot, SETTING_off);
  duration[1] = 10u * settings_value(slot, SETTING_on);
  enabled = settings_value(slot, SETTING_enabled) && duration[0] && duration[1];
  BLINK_CONF_PORT &= (uint8_t)~_BV(BLINK_CONF_BIT);
  lit = false;
  due = millis();
}

void setup(void)
{
  process_init(NULL);
  process_new(&process_type_serial_process0, &serial_process0_proc);
  serial_process0_proc.baud = 9600;
  process_new(&process_type_port, &port_proc);
  BLINK_OUT();
  settings_apply();
}

void loop(void)
{
  process_run();
  uint32_t now = millis();
  if (enabled && (int32_t)(now - due) >= 0) {
    BLINK_TOGGLE();
    lit = !lit;
    due = now + duration[lit];
  }
}
