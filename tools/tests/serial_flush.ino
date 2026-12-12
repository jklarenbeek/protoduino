/* Force the TX ring to wrap repeatedly. With interrupts masked flush
   must poll the register to avoid stalling the second half of the test. */
#include <protoduino.h>
#include <sys/serial.h>
#include <avr/interrupt.h>

static void burst()
{
    for (unsigned i = 0; i < 512; ++i)
        printchar((uint8_t)i);
    while (serial0_flush()) {}
}

void setup()
{
    serial0_open(9600);
    burst();
    cli();
    burst();
    sei();
    print_P(PSTR("<DONE>"));
}

void loop() {}
