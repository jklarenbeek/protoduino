/* A simulated SHT3x and SSD1306 sharing one I2C bus. The first frame
 * shows progress. The second draws a bar for the measured humidity.
 * For a board, initialize the panel and replace the fake controller. */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/uart.h>
#include <lib/bus/i2c.h>

#ifndef ENV_SENSOR
#define ENV_SENSOR 1
#endif
#ifndef ENV_DISPLAY
#define ENV_DISPLAY 1
#endif
static i2c_bus_t bus;
static uint8_t address, pos, bar;
static uint16_t frames, bytes_written, interleaved;
static bool ok = true;

#if ENV_SENSOR
#include <lib/bus/sht3x.h>
static sht3x_t sensor;
#endif
#if ENV_DISPLAY
#include <lib/bus/ssd1306.h>
static ssd1306_t display;
static void render(void *, uint8_t page, uint8_t x, uint8_t *dst, uint8_t n)
{
  while (n--) *dst++ = page == 3 && x++ < bar ? 0x7e : 0;
}
static void draw()
{
  ok &= ssd1306_begin(&display, &bus, 0x3c, 128, 8, 50000, render, NULL) == ERR_SUCCESS;
}
#endif

static uint8_t controller(void *, uint8_t op, uint8_t out, uint8_t *in)
{
  if (op == I2C_START_WRITE || op == I2C_START_READ) {
    address = out;
    pos = 0;
  }
#if ENV_SENSOR
  if (op == I2C_READ_ACK || op == I2C_READ_NACK) {
    static const uint8_t sample[] = {0x66,0x66,0x93,0x80,0,0xa2};
    if (pos >= sizeof(sample)) return ERR_BUS_ERROR;
    *in = sample[pos++];
  }
#endif
#if ENV_DISPLAY
  static bool data;
  if (address == 0x3c && op == I2C_WRITE) {
    if (!pos++) data = out == 0x40;
    else if (data) ++bytes_written;
    return ERR_YIELDING; /* complete on the next poll */
  }
#if ENV_SENSOR
  if (address == 0x3c && op == I2C_STOP && sensor.phase == 2) ++interleaved;
#endif
#endif
  return ERR_SUCCESS;
}

PROCESS_DEFINE(climate, "climate", 3, );
PROCESS_INSTANCE(climate, worker);
PROCESS_THREAD(climate, ev, data)
{
  (void)data;
  if (ev == PROCESS_EVENT_INIT) {
    bus.driver = controller;
#if ENV_SENSOR
    ok &= sht3x_begin(&sensor, &bus, 0x44, 50000) == ERR_SUCCESS;
#endif
#if ENV_DISPLAY
    draw();
#endif
  }
  uint32_t now = micros();
  i2c_step(&bus, now);
#if ENV_SENSOR
  if (sensor.phase) {
    uint8_t rc = sht3x_step(&sensor, now);
    ok &= rc == ERR_SUCCESS || rc == ERR_YIELDING;
  }
#endif
#if ENV_DISPLAY
  if (display.owner) {
    uint8_t rc = ssd1306_step(&display);
    ok &= rc == ERR_SUCCESS || rc == ERR_YIELDING;
    if (rc == ERR_SUCCESS) ++frames;
  }
#if ENV_SENSOR
  if (frames == 1 && !sensor.phase && !display.owner) {
    bar = (uint32_t)sensor.humidity * 128 / 10000;
    draw();
  }
#endif
#endif
  process_poll(pt_process);
  return PT_WAITING;
}

static void send(const char *text)
{
  while (*text) {
    while (!uart0_tx_is_available()) {}
    uart0_tx_write8(*text++);
  }
}
static void number(uint32_t n)
{
  char buf[12], *p = buf + sizeof(buf);
  *--p = 0;
  do { *--p = '0' + n % 10; n /= 10; } while (n);
  send(" ");
  send(p);
}
void setup()
{
  uart0_open(UART_BAUD_9600);
  process_init(NULL);
  ok = process_new(&process_type_climate, &worker) != NULL;
}
void loop()
{
  static uint32_t longest, total;
  static uint16_t turns;
  if (turns == UINT16_MAX) return;
  uint32_t start = micros();
  process_run();
  uint32_t elapsed = micros() - start;
  if (elapsed > longest) longest = elapsed;
  total += elapsed;
  ++turns;
  if (turns < 6500) return;
  /* Faster cores can finish the first frame well before conversion.
   * Finish on the device states, retaining a ceiling for stalled tests. */
  if (turns < 30000 && ok) {
#if ENV_SENSOR
    if (sensor.phase) return;
#endif
#if ENV_DISPLAY
    if (display.owner) return;
#endif
  }
  send("turns");
  number(turns);
  turns = UINT16_MAX;
  send(" us total max");
  number(total);
  number(longest);
#if ENV_SENSOR
  ok &= !sensor.phase && sensor.temperature == 2500 && sensor.humidity == 5000;
  send(" cC cRH");
  number(sensor.temperature);
  number(sensor.humidity);
#endif
#if ENV_DISPLAY
  send(" state bytes frame bytes");
  number(sizeof(display));
  number(bytes_written);
  ok &= frames == 1 + ENV_SENSOR && bytes_written == 1024 * frames;
#if ENV_SENSOR
  send(" during");
  number(interleaved);
  ok &= bar == 64 && interleaved;
#endif
#endif
  send(ok && longest < 1000 ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}
