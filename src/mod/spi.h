#ifndef PROTODUINO_MOD_SPI_H
#define PROTODUINO_MOD_SPI_H

#include <lib/bus/spi.h>
#include <sys/process.h>

#ifndef SPI_CONF_NOW
#include <sys/clock.h>
#define SPI_CONF_NOW() clock_time()
#endif

/* One worker per bus. Set driver and context after process_new(). */
PROCESS_DEFINE(spi, "spi", 3, spi_bus_t bus;);

PROCESS_THREAD(spi, ev, data)
{
  spi_bus_t *bus = &PROCESS_SELF(spi)->bus;
  PROCESS_BEGIN();
  for (;;) {
    PROCESS_WAIT_EVENT_UNTIL(ev == EVENT_INTERVAL && !data);
    if (bus->head) spi_step(bus, SPI_CONF_NOW());
  }
  PROCESS_FINALLY()
  {
    /* Release CS before closing. Drain one waiter per cleanup turn. */
    spi_cancel(bus->head);
    bus->driver = NULL;
    while (bus->head) {
      PROCESS_WAIT_EVENT();
      spi_cancel(bus->head);
    }
  }
  PROCESS_END();
}

#endif
