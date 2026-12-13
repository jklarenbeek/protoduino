/* Storage selection and state. No EEPROM range is reserved by default. */
#ifndef SHELL_CONF_STORAGE
#define SHELL_CONF_STORAGE 0
#endif
#if SHELL_CONF_STORAGE && !SHELL_CONF_READONLY
#if !SHELL_CONF_SETTINGS
#error "Presets need SHELL_CONF_SETTINGS"
#endif
#ifndef SHELL_CONF_PRESETS
#define SHELL_CONF_PRESETS 1
#endif
#ifndef SHELL_CONF_SCHEMA
#define SHELL_CONF_SCHEMA 1
#endif
#ifndef SHELL_CONF_EEPROM_AT
#error "Choose a non-overlapping SHELL_CONF_EEPROM_AT address"
#endif
#define SHELL_NV_BYTES (SHELL_CONF_LINE + 5)
#define SHELL_NV_END (SHELL_CONF_EEPROM_AT + 2UL * SHELL_CONF_PRESETS * SHELL_NV_BYTES)
#if SHELL_CONF_PRESETS < 1 || SHELL_CONF_PRESETS > 255 || SHELL_NV_END > 65536UL || SHELL_CONF_SCHEMA > 255
#error "Invalid shell preset layout"
#endif
#if defined(__AVR__) && !defined(SHELL_CONF_STORE_READY)
#include <avr/eeprom.h>
#if SHELL_NV_END > E2END + 1UL
#error "Shell presets exceed EEPROM"
#endif
#define SHELL_CONF_STORE_READY() eeprom_is_ready()
#define SHELL_CONF_STORE_READ(at) eeprom_read_byte((const uint8_t *)(uintptr_t)(at))
#define SHELL_CONF_STORE_WRITE(at, byte) eeprom_update_byte((uint8_t *)(uintptr_t)(at), (byte))
#endif
#if !defined(SHELL_CONF_STORE_READY) || !defined(SHELL_CONF_STORE_READ) || !defined(SHELL_CONF_STORE_WRITE)
#error "Provide ready, read and byte update callbacks for this storage"
#endif
#define SHELL_SAY_NV 'N'
typedef struct {
  uint16_t at, pos;
  uint8_t phase, index, crc, generation, newest, selected;
  bool save, valid;
} shell_nv_t;
#define SHELL_NV_FIELDS shell_nv_t nv;
#else
#define SHELL_NV_FIELDS
#endif
