/* Connect a push button from D2 (Uno or Mega) or GP2 (Pico) to ground.
 * The LED follows a press and release once each level has settled.
 * The button source samples once per tick. Other processes keep running.
 */
#define TICK_CONF_MILLIS 1
#include <protoduino.h>
#include <sys/tick.h>
#include <mod/button.h>
#include <mod/blink.h>

#ifndef BUTTON_DEMO_DEBOUNCE_MS
#define BUTTON_DEMO_DEBOUNCE_MS 10
#endif

PROCESS_INSTANCE(button, key);
PROCESS_INSTANCE(blink, led);
static bool connected;

static bool key_pressed(void *)
{
#if defined(CC_ARCH_RP2)
  return !gpio_get(2);
#elif defined(__AVR_ATmega2560__) || defined(__AVR_ATmega1280__)
  return !(PINE & _BV(PE4));
#else
  return !(PIND & _BV(PD2));
#endif
}

void setup()
{
#if defined(CC_ARCH_RP2)
  gpio_init(2);
  gpio_set_dir(2, GPIO_IN);
  gpio_pull_up(2);
#elif defined(__AVR_ATmega2560__) || defined(__AVR_ATmega1280__)
  DDRE &= ~_BV(PE4);
  PORTE |= _BV(PE4);
#else
  DDRD &= ~_BV(PD2);
  PORTD |= _BV(PD2);
#endif
  process_init(NULL);
  process_new(&process_type_button, &key);
  key.read = key_pressed;
  key.debounce_ms = BUTTON_DEMO_DEBOUNCE_MS;
  process_new(&process_type_blink, &led);
  tick_start();
}

void loop()
{
  process_run();
  if (!connected)
    connected = process_connect(&key.base, &led.base);
  tick_run();
}
