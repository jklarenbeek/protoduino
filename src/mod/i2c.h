#ifndef PROTODUINO_MOD_I2C_H
#define PROTODUINO_MOD_I2C_H

#include <lib/bus/i2c.h>
#include <sys/process.h>

#ifndef I2C_CONF_NOW
#include <sys/clock.h>
#define I2C_CONF_NOW() clock_time()
#endif

/* One instance per controller. Set bus.driver and bus.context after
 * process_new(). The default time unit is a microsecond. */
PROCESS_DEFINE(i2c, "i2c", 3, i2c_bus_t bus;);

PROCESS_THREAD(i2c, ev, data)
{
  i2c_bus_t *bus = &PROCESS_SELF(i2c)->bus;
  PROCESS_BEGIN();
  for (;;) {
    PROCESS_WAIT_EVENT_UNTIL(ev == EVENT_INTERVAL && !data);
    if (bus->head) i2c_step(bus, I2C_CONF_NOW());
  }
  PROCESS_FINALLY()
  {
    /* Abort once, close submissions and release one waiter per turn.
     * A client may also cancel its own request between cleanup turns. */
    i2c_cancel(bus->head);
    bus->driver = NULL;
    while (bus->head) {
      PROCESS_WAIT_EVENT();
      i2c_cancel(bus->head);
    }
  }
  PROCESS_END();
}

#endif
