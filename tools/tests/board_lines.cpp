/* Record the actual probe's virtual wires. No board, serial port or SDK. */
#include <cstdint>
#include <cstdio>

#define BOARD_HOST 1
#define BOARD_MODEL 1
#define UART_BAUD_9600 9600
static uint32_t now_us, tick;
static bool recording;
static uint32_t clock_time() { return now_us; }
static void uart0_open(int) {}
static bool uart0_tx_is_available() { return true; }
static void uart0_tx_write8(char c) { std::fputc(c, stderr); }

#if BOARD_BUS == 1
static void trace_lines(bool scl, bool sda)
{
  if (!recording) return;
  std::printf("%.9f,%d,%d\n", (now_us * 1000 + ++tick) * 1e-9, scl, sda);
}
#elif BOARD_BUS == 3
static void trace_lines(uint8_t levels)
{
  if (!recording) return;
  bool mosi = levels & 8;
  std::printf("%.9f,%d,%d,%d,%d,%d\n", (now_us * 1000 + ++tick) * 1e-9,
              !!(levels & 32), mosi, mosi, !!(levels & 4), !!(levels & 2));
}
#endif

#include "board_bus.ino"

int main()
{
  setup();
  recording = true;
#if BOARD_BUS == 1
  std::puts("time_s,SCL,SDA");
  trace_lines(true, true);
#else
  std::puts("time_s,SCK,MOSI,MISO,CS_A,CS_B");
  trace_lines(outputs);
#endif
  for (; !done && now_us < 600000; now_us += 2) {
    tick = 0;
    loop();
  }
  return !done;
}
