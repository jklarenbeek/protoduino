#ifndef PROTODUINO_LIB_SHT3X_H
#define PROTODUINO_LIB_SHT3X_H
#include <lib/bus/i2c.h>

/* SHT3x-DIS single-shot measurement without clock stretching.
 * Supply microseconds to both sht3x_step and the shared i2c_step. */
#ifndef SHT3X_CONF_CONVERSION_US
#define SHT3X_CONF_CONVERSION_US 16000UL
#endif
#ifndef SHT3X_CONF_CALIBRATION
#define SHT3X_CONF_CALIBRATION 1
#endif

typedef struct {
  i2c_request_t request;
  i2c_bus_t *owner;
  uint32_t started;
  uint8_t bytes[6], phase;
#if SHT3X_CONF_CALIBRATION
  int16_t temperature_offset, humidity_offset; /* hundredths */
#endif
  int16_t temperature; /* hundredths of a degree Celsius */
  uint16_t humidity;   /* hundredths of a percent */
} sht3x_t;

static inline uint8_t sht3x_crc(const uint8_t *p)
{
  uint8_t crc = 0xff;
  for (uint8_t i = 0; i < 2; ++i) {
    crc ^= p[i];
    for (uint8_t k = 0; k < 8; ++k)
      crc = (uint8_t)((crc << 1) ^ ((crc & 128) ? 0x31 : 0));
  }
  return crc;
}

static inline uint8_t sht3x_decode(sht3x_t *s)
{
  const uint8_t *b = s->bytes;
  if (sht3x_crc(b) != b[2] || sht3x_crc(b + 3) != b[5]) return ERR_BIN_CHECKSUM;
  uint16_t t = ((uint16_t)b[0] << 8) | b[1], h = ((uint16_t)b[3] << 8) | b[4];
  int32_t temp = (int32_t)((17500UL * t + 32767) / 65535) - 4500;
  int32_t rh = (int32_t)((10000UL * h + 32767) / 65535);
#if SHT3X_CONF_CALIBRATION
  temp += s->temperature_offset;
  rh += s->humidity_offset;
#endif
  s->temperature = temp < INT16_MIN ? INT16_MIN : temp > INT16_MAX ? INT16_MAX : (int16_t)temp;
  s->humidity = rh < 0 ? 0 : rh > 10000 ? 10000 : (uint16_t)rh;
  return ERR_SUCCESS;
}

static inline uint8_t sht3x_begin(sht3x_t *s, i2c_bus_t *bus, uint8_t address, uint32_t timeout)
{
  if (!s || (address != 0x44 && address != 0x45)) return ERR_ARG_INVALID;
  if (s->phase || s->request.bus) return ERR_IO_BUSY;
  s->bytes[0] = 0x24;
  s->bytes[1] = 0;
  s->request.address = address;
  s->request.timeout = timeout;
  s->request.tx = s->bytes;
  s->request.tx_len = 2;
  s->request.rx_len = 0;
  uint8_t rc = i2c_submit(bus, &s->request);
  if (rc == ERR_SUCCESS) {
    s->owner = bus;
    s->phase = 1;
  }
  return rc;
}

static inline void sht3x_cancel(sht3x_t *s)
{
  i2c_cancel(&s->request);
  s->phase = 0;
  s->owner = NULL;
}

static inline uint8_t sht3x_step(sht3x_t *s, uint32_t now)
{
  if (!s || !s->phase) return ERR_ARG_INVALID;
  if (s->request.bus) return ERR_YIELDING;
  uint8_t rc = s->request.status;
  if (rc == ERR_SUCCESS) {
    if (s->phase == 1) {
      s->started = now;
      s->phase = 2;
      return ERR_YIELDING;
    }
    if (s->phase == 2) {
      if ((uint32_t)(now - s->started) < SHT3X_CONF_CONVERSION_US) return ERR_YIELDING;
      s->request.tx_len = 0;
      s->request.rx_len = sizeof(s->bytes);
      s->request.rx = s->bytes;
      rc = i2c_submit(s->owner, &s->request);
      if (rc == ERR_SUCCESS) {
        s->phase = 3;
        return ERR_YIELDING;
      }
    } else rc = sht3x_decode(s);
  }
  s->phase = 0;
  s->owner = NULL;
  return rc;
}
#endif
