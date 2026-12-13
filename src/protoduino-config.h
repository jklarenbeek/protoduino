// file: ./src/protoduino-config.h

#ifndef __PROTODUINO_CONFIG_H__
#define __PROTODUINO_CONFIG_H__

#include "./sys/errors.conf.h"
#include "./sys/serial.conf.h"
#include "./sys/ipc.conf.h"
#include "./sys/pt/pipe.conf.h"
#include "./sys/process.conf.h"
#include "./lib/text/regex/regex.conf.h"

// AVR sense and vcc processes can share a sketch-owned adc_bus_t.
#ifndef ADC_CONF_ASYNC
#define ADC_CONF_ASYNC 0
#endif

#endif
